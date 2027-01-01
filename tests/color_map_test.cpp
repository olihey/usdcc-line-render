// The colors of a texture, as brushes of any width mix them.
#include "core/colorMap.h"
#include "solids.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

using Wrap = ClearMap::Wrap;

const GfVec3f kRed(0.8f, 0.05f, 0.05f), kBlue(0.05f, 0.1f, 0.7f), kGrey(0.4f, 0.4f, 0.4f);

ColorMap mapOf(int width, int height, const std::function<GfVec3f(int x, int y)>& color, Wrap wrap = Wrap::kRepeat,
               const GfMatrix3d& transform = GfMatrix3d(1.0))
{
    std::vector<GfVec3f> values;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            values.push_back(color(x, y));
    ClearMap::Layout layout;
    layout.wrap[0] = layout.wrap[1] = wrap;
    layout.transform = transform;
    return ColorMap(width, height, std::move(values), layout, kGrey);
}

bool isLike(const GfVec3f& a, const GfVec3f& b, float off = 0.002f)
{
    return std::abs(a[0] - b[0]) < off && std::abs(a[1] - b[1]) < off && std::abs(a[2] - b[2]) < off;
}

// The left half is red and the right one blue.
GfVec3f halves(int x, int width) { return x < width / 2 ? kRed : kBlue; }

void testPlace()
{
    const ColorMap map = mapOf(64, 32, [](int x, int) { return halves(x, 64); });
    check(isLike(map.at(GfVec2d(0.25, 0.5), 1.0), kRed) && isLike(map.at(GfVec2d(0.75, 0.5), 1.0), kBlue), "a place has its color");
    check(isLike(map.at(GfVec2d(0.5, 0.5), 1.0), (kRed + kBlue) * 0.5f), "right between two it is both");
    check(isLike(map.mean(), (kRed + kBlue) * 0.5f), "and so is the mean");
    check(isLike(map.at(GfVec2d(0.25, 0.5), 1e9), map.mean()), "which the widest brush has");
    check(isLike(map.at(GfVec2d(1.25, -3.5), 1.0), kRed), "it repeats");
    check(std::abs(map.density() - 64.0 * 32.0) < 1e-6, "all values are on a square of 1");
    const double none = std::numeric_limits<double>::quiet_NaN();
    const GfVec3f odd = map.at(GfVec2d(none, 0.5), none);
    check(std::isfinite(odd[0]) && std::isfinite(map.mostAt(GfVec2d(0.5, none), none)[0]), "what is no number has a color, too");

    const ColorMap mirrored = mapOf(64, 32, [](int x, int) { return halves(x, 64); }, Wrap::kMirror);
    check(isLike(mirrored.at(GfVec2d(1.25, 0.5), 1.0), kBlue), "it is mirrored");
    const ColorMap clamped = mapOf(64, 32, [](int x, int) { return halves(x, 64); }, Wrap::kClamp);
    check(isLike(clamped.at(GfVec2d(7.25, 0.5), 1.0), kBlue), "the last color goes on");
    const ColorMap single = mapOf(64, 32, [](int x, int) { return halves(x, 64); }, Wrap::kOutside);
    check(isLike(single.at(GfVec2d(7.25, 0.5), 1.0), kGrey), "there is another color outside");
    GfMatrix3d twice(1.0);
    twice[0][0] = 2.0;
    const ColorMap scaled = mapOf(64, 32, [](int x, int) { return halves(x, 64); }, Wrap::kRepeat, twice);
    check(isLike(scaled.at(GfVec2d(0.375, 0.5), 1.0), kBlue) && std::abs(scaled.density() - 2.0 * 64.0 * 32.0) < 1e-6,
          "it lies as its layout says");
}

// Nothing jumps as a brush moves or gets wider.
void testEven()
{
    const ColorMap map = mapOf(63, 50, [](int x, int y) { return (x / 8 + y / 8) % 2 ? kRed : kBlue; });
    float most = 0.0f;
    for (const double width : {1.0, 3.0, 9.0, 40.0})
        for (int i = 0; i < 4000; ++i)
            most = std::max(most, differenceOf(map.at(GfVec2d(i / 4000.0, 0.31), width), map.at(GfVec2d((i + 1) / 4000.0, 0.31), width)));
    check(most < 0.05f, "along a way: " + std::to_string(most));
    most = 0.0f;
    for (int i = 0; i < 4000; ++i)
        most = std::max(most, differenceOf(map.at(GfVec2d(0.4, 0.3), 0.5 + i * 0.02), map.at(GfVec2d(0.4, 0.3), 0.52 + i * 0.02)));
    check(most < 0.02f, "and as it gets wider: " + std::to_string(most));
}

void testPalette()
{
    const auto has = [](const ColorMap& map, const GfVec3f& color) {
        return std::any_of(map.palette().begin(), map.palette().end(), [&](const GfVec3f& one) { return differenceOf(one, color) < 0.02f; });
    };
    const ColorMap one = mapOf(40, 40, [](int, int) { return kRed; });
    check(one.palette().size() == 1 && has(one, kRed), "one color is one");
    // A few dots of another color count, too.
    const ColorMap dots = mapOf(600, 600, [](int x, int y) { return x % 100 < 20 && y % 100 < 20 ? kBlue : x < 300 ? kRed : kGrey; });
    check(dots.palette().size() == 3 && has(dots, kRed) && has(dots, kBlue) && has(dots, kGrey),
          "three colors are three: " + std::to_string(dots.palette().size()));
    const ColorMap all = mapOf(256, 256, [](int x, int y) { return GfVec3f(float(x) / 255.0f, float(y) / 255.0f, float((x * 7 + y * 3) % 256) / 255.0f); });
    check(all.palette().size() > 3 && all.palette().size() <= 8, "of many there are a few: " + std::to_string(all.palette().size()));

    // Grey is between black and white, and has its own place. It is not between the two where they meet.
    const GfVec3f black(0.02f), white(0.9f), between(0.3f);
    const ColorMap map = mapOf(600, 30, [&](int x, int) { return x < 200 ? black : x < 400 ? white : between; }, Wrap::kClamp);
    check(map.palette().size() == 3, "they are three");
    for (const double width : {1.0, 10.0, 40.0})
    {
        int third = 0, wrong = 0;
        for (int i = 0; i < 1000; ++i)
        {
            const double x = 0.1 + 0.45 * i / 1000.0;
            const GfVec3f& most = map.mostAt(GfVec2d(x, 0.5), width);
            const bool isBlack = differenceOf(most, black) < 0.02f, isWhite = differenceOf(most, white) < 0.02f;
            third += !isBlack && !isWhite;
            wrong += std::abs(x - 1.0 / 3.0) * 600.0 > width && isBlack != (x < 1.0 / 3.0);
        }
        check(third == 0 && wrong == 0, "where two meet there is no third one, for a width of " + std::to_string(width) + ": " +
                                            std::to_string(third) + ", " + std::to_string(wrong));
    }

    const ColorMap fine = mapOf(256, 256, [](int x, int) { return x % 2 ? kRed : kBlue; });
    const auto mostIs = [&](double width) { return fine.mostAt(GfVec2d(0.3, 0.3), width); };
    check(isLike(mostIs(8.0), fine.mean()), "what is finer than the width is mixed");
    check(isLike(mostIs(0.25), kRed, 0.01f) || isLike(mostIs(0.25), kBlue, 0.01f), "and from close it is not");
}

}  // namespace

int main(int argc, char** argv)
{
    const std::map<std::string, void (*)()> cases = {{"place", testPlace}, {"even", testEven}, {"palette", testPalette}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: color_map_test <case>\n");
        return 2;
    }
    found->second();
    return failures == 0 ? 0 : 1;
}
