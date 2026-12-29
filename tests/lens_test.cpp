// Depth of field: how far a lens spreads what is not in focus, first without Hydra and then in pictures.
#include "core/lens.h"

#include "viewport.h"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdRender/settings.h>

#include <functional>
#include <map>

namespace {

const SdfPath kCamera("/Camera");

bool isNear(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

std::string text(double value) { return std::to_string(value); }

// 1 unit at a distance of 10 is 20 pixels, and the lens spreads what is infinitely far away by 10.
usdcc_npr::Frame lensFrame(int size = kSize)
{
    usdcc_npr::Frame frame;
    GfFrustum frustum;
    frustum.SetPerspective(2.0 * GfRadiansToDegrees(std::atan(0.5)), true, 1.0, 1.0, 101.0);
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.width = frame.height = size;
    frame.window = GfRect2i(GfVec2i(0), size, size);
    frame.settings.depthOfField = true;
    frame.lens.focus = 10.0;
    frame.lens.radius = 100.0 * usdcc_npr::pixelSize(frame);
    return frame;
}

// The depth buffer's number for a distance.
float depthAt(const usdcc_npr::Frame& frame, double distance)
{
    return float(frame.projection.Transform(GfVec3d(0.0, 0.0, -distance))[2] * 0.5 + 0.5);
}

using Paint = std::function<bool(int x, int y, GfVec4f* color, double* distance)>;

usdcc_npr::Image paint(const usdcc_npr::Frame& frame, const Paint& at)
{
    usdcc_npr::Image image;
    image.reset(frame.width, frame.height);
    for (int y = 0; y < frame.height; ++y)
        for (int x = 0; x < frame.width; ++x)
        {
            GfVec4f color(0.0f, 0.0f, 0.0f, 1.0f);
            double distance = 0.0;
            if (!at(x, y, &color, &distance))
                continue;
            const size_t pixel = size_t(y) * size_t(frame.width) + size_t(x);
            std::copy(color.data(), color.data() + 4, &image.color[4 * pixel]);
            if (distance > 0.0)
                image.depth[pixel] = depthAt(frame, distance);
        }
    return image;
}

float alphaAt(const usdcc_npr::Image& image, int x, int y)
{
    return image.color[(size_t(y) * size_t(image.width) + size_t(x)) * 4 + 3];
}

double sumOf(const usdcc_npr::Image& image)
{
    double sum = 0.0;
    for (size_t i = 3; i < image.color.size(); i += 4)
        sum += double(image.color[i]);
    return sum;
}

void blur(const usdcc_npr::Frame& frame, usdcc_npr::Image* image, const char* what)
{
    check(usdcc_npr::blurLines(frame, nullptr, {}, image), std::string("is not stopped: ") + what);
}

void testPoints()
{
    const usdcc_npr::Frame frame = lensFrame();
    check(isNear(usdcc_npr::blurAt(frame, 10.0), 0.0, 1e-9), "what is in focus is sharp");
    check(isNear(usdcc_npr::blurAt(frame, 20.0), 5.0, 1e-6), "twice as far is spread by half of the most");
    check(isNear(usdcc_npr::blurAt(frame, 5.0), 10.0, 1e-6), "half as far by as much as what is infinitely far");

    for (const double distance : {20.0, 5.0, 12.0})
    {
        const Paint point = [&](int x, int y, GfVec4f*, double* d) { return *d = distance, x == 100 && y == 90; };
        usdcc_npr::Image image = paint(frame, point);
        const std::vector<float> depth = image.depth;
        blur(frame, &image, "a point");
        const double radius = usdcc_npr::blurAt(frame, distance) + 0.5;
        check(isNear(sumOf(image), 1.0, 1e-3), "a point keeps all of its color: " + text(sumOf(image)));
        double worst = 0.0, moment = 0.0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
            {
                const double r = std::hypot(x - 100, y - 90), a = double(alphaAt(image, x, y));
                moment += a * r * r;
                const double wanted = r < radius - 1.0 ? 1.0 / (3.14159265 * radius * radius) : 0.0;
                if (r < radius - 1.0 || r > radius + 1.0)
                    worst = std::max(worst, std::abs(a - wanted) / (1.0 / (3.14159265 * radius * radius)));
            }
        check(worst < 0.05, "it is an even disc: " + text(worst));
        // The mean square of the distance from the middle of a disc is half of its radius squared.
        check(isNear(std::sqrt(2.0 * moment), radius, 0.15), "of the right size: " + text(std::sqrt(2.0 * moment)) +
                                                                 " for " + text(radius));
        check(image.depth == depth, "the depth stays where it was");
    }

    // Nothing to do.
    const Paint line = [](int x, int, GfVec4f* c, double* d) {
        return *c = GfVec4f(.2f, .1f, 0, .5f), *d = 10.0, x == 50;
    };
    usdcc_npr::Image image = paint(frame, line);
    const std::vector<float> before = image.color;
    blur(frame, &image, "in focus");
    check(image.color == before, "a line in focus stays as it is");
    for (int i = 0; i < 4; ++i)
    {
        usdcc_npr::Frame other = frame;
        const char* const names[] = {"the setting", "a radius", "a focus", "a perspective"};
        if (i == 0)
            other.settings.depthOfField = false;
        else if (i == 1)
            other.lens.radius = 0.0;
        else if (i == 2)
            other.lens.focus = 0.0;
        else
            other.projection[3][3] = 1.0;
        check(!usdcc_npr::hasBlur(other), std::string("no blur without ") + names[i]);
    }
    image = paint(frame, [](int x, int y, GfVec4f*, double* d) { return *d = 30.0, x == y; });
    check(!usdcc_npr::blurLines(frame, nullptr, [] { return true; }, &image), "can be stopped");
}

void testLines()
{
    const usdcc_npr::Frame frame = lensFrame();
    // A line of 4 pixels, all of it at 20: it is spread by 5.
    usdcc_npr::Image image =
        paint(frame, [](int x, int, GfVec4f*, double* d) { return *d = 20.0, x >= 98 && x < 102; });
    blur(frame, &image, "a line");
    double least = 1e9, most = 0.0;
    for (int y = 0; y < kSize; ++y)
    {
        double across = 0.0;
        for (int x = 0; x < kSize; ++x)
            across += double(alphaAt(image, x, y));
        least = std::min(least, across);
        most = std::max(most, across);
    }
    check(isNear(least, 4.0, 1e-2) && isNear(most, 4.0, 1e-2),
          "a line is as heavy as before, up to the borders of the picture: " + text(least) + " to " + text(most));
    check(alphaAt(image, 100, 100) < 0.6f && alphaAt(image, 105, 100) > 0.05f, "and is wider and paler");
    check(alphaAt(image, 108, 100) < 1e-4f, "but no wider than the lens says");

    // Solid all over, from before the focus to behind it. No seam where one amount of blur follows another.
    image = paint(frame, [](int, int y, GfVec4f*, double* d) { return *d = 7.0 + 0.04 * y, true; });
    blur(frame, &image, "a plane");
    float worst = 1.0f, atBorder = 1.0f;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            float& least = y < 10 || y >= kSize - 10 ? atBorder : worst;
            least = std::min(least, alphaAt(image, x, y));
        }
    check(worst > 0.98f, "what is solid stays so on the way through the focus: " + text(worst));
    // There the picture is mirrored, and the blur does not go on as it did.
    check(atBorder > 0.96f, "and nearly so at the borders: " + text(atBorder));
    check(*std::max_element(image.color.begin(), image.color.end()) <= 1.0f, "nothing covers more than a pixel");

    // Red in focus beside blue far behind it: the blue ends up behind.
    image = paint(frame, [](int x, int, GfVec4f* c, double* d) {
        const bool isNear = x >= 90 && x < 100;
        *c = isNear ? GfVec4f(1, 0, 0, 1) : GfVec4f(0, 0, 1, 1);
        *d = isNear ? 10.0 : 40.0;
        return x >= 90 && x < 104;
    });
    blur(frame, &image, "two colors");
    const float* c = &image.color[(100 * size_t(kSize) + 97) * 4];
    check(isNear(c[0], 1.0, 1e-3) && c[2] < 1e-3f, "a sharp line covers the blur of one behind it");
    check(alphaAt(image, 107, 100) > 0.05f, "which shows beside it");

    // The other way around: blue before the focus lies over red.
    image = paint(frame, [](int x, int, GfVec4f* c, double* d) {
        const bool isBlue = x >= 100;
        *c = isBlue ? GfVec4f(0, 0, 1, 1) : GfVec4f(1, 0, 0, 1);
        *d = isBlue ? 5.0 : 10.0;
        return x >= 90 && x < 110;
    });
    blur(frame, &image, "two colors, the other way around");
    c = &image.color[(100 * size_t(kSize) + 97) * 4];
    check(c[2] > 0.1f && isNear(c[0] + c[2], 1.0, 1e-3), "a blurred line lies over a sharp one behind it");

    // Color without a depth, such as smudges, is as blurred as the line beside it.
    image = paint(frame, [](int x, int, GfVec4f*, double* d) {
        return *d = x == 100 ? 20.0 : 0.0, x >= 97 && x < 104;
    });
    usdcc_npr::Image whole =
        paint(frame, [](int x, int, GfVec4f*, double* d) { return *d = 20.0, x >= 97 && x < 104; });
    blur(frame, &image, "a haze");
    blur(frame, &whole, "a wide line");
    check(image.color == whole.color, "what has no depth takes it from beside it");

    // One picture, whatever is around it.
    usdcc_npr::Frame part = lensFrame();
    part.width = part.height = kSize + 40;
    part.window = GfRect2i(GfVec2i(15, 25), kSize, kSize);
    usdcc_npr::Image larger;
    larger.reset(part.width, part.height);
    image = paint(frame, [](int x, int y, GfVec4f*, double* d) { return *d = 20.0, (x + 2 * y) % 41 < 3; });
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            const size_t from = at(x, y), to = size_t(y + 25) * size_t(part.width) + size_t(x + 15);
            std::copy_n(&image.color[4 * from], 4, &larger.color[4 * to]);
            larger.depth[to] = image.depth[from];
        }
    blur(frame, &image, "a picture");
    blur(part, &larger, "a window in a larger one");
    double off = 0.0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            off = std::max(off, std::abs(double(alphaAt(image, x, y)) - double(alphaAt(larger, x + 15, y + 25))));
    check(off == 0.0, "a window has the same picture as one of its size: " + text(off));
}

float alpha(const Result& result, int x, int y) { return result.color[at(x, y) * 4 + 3]; }

float across(const Result& result, int first, int last, int y)
{
    float sum = 0.0f;
    for (int x = first; x <= last; ++x)
        sum += alpha(result, x, y);
    return sum;
}

float widest(const Result& result, int first, int last, int y)
{
    float most = 0.0f;
    for (int x = first; x <= last; ++x)
        most = std::max(most, alpha(result, x, y));
    return most;
}

// A camera at z = 10 that looks down, with 200 pixels for 10 units at the origin, where it is focused. What is
// infinitely far away is spread by 10 pixels.
UsdStageRefPtr lensStage()
{
    UsdStageRefPtr stage = newStage();
    const UsdGeomCamera camera = UsdGeomCamera::Get(stage, kCamera);
    camera.GetProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.GetHorizontalApertureAttr().Set(50.0f);
    camera.GetVerticalApertureAttr().Set(50.0f);
    camera.CreateFocalLengthAttr().Set(50.0f);
    camera.GetClippingRangeAttr().Set(GfVec2f(1, 101));
    // A focal length of 5 units, and an opening of 1 unit across: 0.5 units at 200 / 10 pixels each.
    camera.CreateFStopAttr().Set(5.0f);
    camera.CreateFocusDistanceAttr().Set(10.0f);
    return stage;
}

// Two panels: one in focus from 60 to 140 pixels, and one twice as far away from 40 to 160.
UsdStageRefPtr panelStage()
{
    UsdStageRefPtr stage = lensStage();
    addPanel(stage, "/World/Near", 2.0f, 0.0f);
    addPanel(stage, "/World/Far", 6.0f, -10.0f);
    return stage;
}

void testPicture()
{
    UsdStageRefPtr stage = panelStage();
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(4.0f));
    const Result sharp = viewport.render();
    check(widest(sharp, 30, 50, 100) > 0.99f && isNear(across(sharp, 30, 50, 100), 4.0, 0.05),
          "without the setting all lines are sharp");

    viewport.set("npr:depthOfField", VtValue(true));
    const Result blurred = viewport.render();
    check(widest(blurred, 55, 65, 100) > 0.99f && isNear(across(blurred, 58, 62, 100), 4.0, 0.05),
          "the line in focus is sharp");
    check(isNear(across(blurred, 25, 55, 100), 4.0, 0.05) && widest(blurred, 30, 50, 100) < 0.6f,
          "the one behind it is as heavy, but spread");
    check(alpha(blurred, 34, 100) > 0.02f && alpha(blurred, 31, 100) < 1e-3f,
          "by 5 pixels: " + text(alpha(blurred, 34, 100)) + ", " + text(alpha(blurred, 31, 100)));
    check(blurred.primId == sharp.primId && blurred.depth == sharp.depth, "picking finds lines where they were");

    // The camera's numbers count, and a change of them is a new picture.
    const UsdGeomCamera camera = UsdGeomCamera::Get(stage, kCamera);
    camera.GetFocusDistanceAttr().Set(20.0f);
    const Result behind = viewport.render();
    check(widest(behind, 30, 50, 100) > 0.99f && widest(behind, 55, 65, 100) < 0.6f, "the focus can move");
    camera.GetFStopAttr().Set(0.0f);
    check(viewport.render().color == sharp.color, "an f-stop of 0 blurs nothing");
    camera.GetFStopAttr().Set(5.0f);
    camera.GetFocusDistanceAttr().Set(0.0f);
    check(viewport.render().color == sharp.color, "nor does a focus distance of 0");
    camera.GetFocusDistanceAttr().Set(10.0f);
    check(viewport.render().color == blurred.color, "the same lens gives the same picture again");
    viewport.set("npr:depthOfField", VtValue(false));
    check(viewport.render().color == sharp.color, "and the setting turns it off");
}

void testCovered()
{
    // The panel in front reaches to pixel 140. One behind it ends a little beyond that, and is spread by 5 pixels.
    UsdStageRefPtr stage = lensStage();
    addPanel(stage, "/World/Near", 2.0f, 0.0f);
    const UsdGeomMesh back = addPanel(stage, "/World/Far", 4.3f, -10.0f);
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(4.0f));
    viewport.set("npr:outline:show", VtValue(true));
    viewport.set("npr:depthOfField", VtValue(true));
    // The far line is at 143, and the near one covers 138 to 142.
    const Result result = viewport.render();
    check(widest(result, 100, 137, 100) < 0.01f,
          "no blur reaches over a sharp surface in front: " + text(widest(result, 100, 137, 100)));
    check(alpha(result, 146, 100) > 0.05f, "but it shows beside it");

    // Hidden line removal off: the surface is not there.
    viewport.set("npr:hideOccluded", VtValue(false));
    // Two of its columns lie under the near one, so what gets here is little.
    const float through = alpha(viewport.render(), 137, 100);
    check(through > 0.03f, "unless surfaces hide nothing: " + text(through));
    viewport.set("npr:hideOccluded", VtValue(true));

    // Hidden lines are behind something, and must not vanish.
    back.GetPointsAttr().Set(VtVec3fArray{GfVec3f(-2, -2, -10), GfVec3f(0, -2, -10), GfVec3f(2, -2, -10),
                                         GfVec3f(-2, 2, -10), GfVec3f(0, 2, -10), GfVec3f(2, 2, -10)});
    check(widest(viewport.render(), 70, 130, 100) < 0.01f, "a hidden line is not drawn");
    viewport.set("npr:hidden:show", VtValue(true));
    viewport.set("npr:hidden:width", VtValue(4.0f));
    viewport.set("npr:hidden:dashes", VtValue(std::string("1000 0")));
    const float hidden = across(viewport.render(), 100, 134, 100);
    check(isNear(hidden, 4.0, 0.05), "a hidden line is blurred and stays: " + text(hidden));
}

void testUnlined()
{
    // As above, but the panel in front has no lines, so none of them tells where it ends: at pixels 60 and 140.
    UsdStageRefPtr stage = lensStage();
    const UsdGeomMesh front = addPanel(stage, "/World/Near", 2.0f, 0.0f);
    addPanel(stage, "/World/Far", 4.3f, -10.0f);
    const UsdPrim style = stage->DefinePrim(SdfPath("/None"), TfToken("LineStyle"));
    style.CreateAttribute(TfToken("npr:show"), SdfValueTypeNames->Bool, true).Set(false);
    front.GetPrim().CreateRelationship(TfToken("npr:style"), true).SetTargets({style.GetPath()});
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(4.0f));
    viewport.set("npr:depthOfField", VtValue(true));
    const Result covered = viewport.render();
    front.GetPrim().SetActive(false);
    const Result open = viewport.render();
    float inside = 0.0f, off = 0.0f;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            if (x >= 60 && x < 140 && y >= 60 && y < 140)
                inside = std::max(inside, alpha(covered, x, y));
            else
                off = std::max(off, std::abs(alpha(covered, x, y) - alpha(open, x, y)));
    check(alpha(open, 138, 100) > 0.1f && inside < 1e-3f, "a surface without lines cuts blur off: " + text(inside));
    check(off < 1e-3f, "at its very border: " + text(off));
}

void testPaper()
{
    UsdStageRefPtr stage = panelStage();
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(4.0f));
    viewport.set("npr:paper:show", VtValue(true));
    viewport.set("npr:paper:kind", VtValue(TfToken("rough")));
    viewport.set("npr:grain:size", VtValue(4.0f));
    const Result sharp = viewport.render();
    viewport.set("npr:depthOfField", VtValue(true));
    const Result blurred = viewport.render();
    bool isOpaque = true, isSheetSame = true;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            isOpaque = isOpaque && alpha(blurred, x, y) > 0.999f;
            // Where no line gets.
            if (x < 25 || x > 175 || (x > 70 && x < 130 && y > 70 && y < 130))
                for (size_t i = 0; i < 3; ++i)
                    isSheetSame = isSheetSame && blurred.color[at(x, y) * 4 + i] == sharp.color[at(x, y) * 4 + i];
        }
    check(isOpaque, "the sheet is opaque");
    check(isSheetSame, "and stays sharp");
    check(blurred.color != sharp.color, "while the lines on it do not");

    // All media go through the lens.
    viewport.set("npr:paper:show", VtValue(false));
    for (const char* medium : {"pencil", "pastel", "crayon", "oil", "watercolor", "airbrush"})
    {
        viewport.set("npr:medium", VtValue(TfToken(medium)));
        viewport.set("npr:width", VtValue(10.0f));
        viewport.set("npr:depthOfField", VtValue(false));
        const Result before = viewport.render();
        viewport.set("npr:depthOfField", VtValue(true));
        const Result after = viewport.render();
        const auto sum = [](const Result& result) {
            float all = 0.0f;
            for (int y = 80; y < 120; ++y)
                all += across(result, 15, 54, y);
            return all;
        };
        check(sum(before) > 40.0f && isNear(sum(after) / sum(before), 1.0, 0.05),
              std::string(medium) + " keeps its weight: " + text(sum(after) / sum(before)));
        // The far line's own border is at 35.
        const auto beside = [](const Result& result) {
            float all = 0.0f;
            for (int y = 80; y < 120; ++y)
                all += across(result, 30, 33, y);
            return all;
        };
        check(beside(after) > beside(before) + 1.0f, std::string("and spreads"));
    }
}

void testStage()
{
    UsdStageRefPtr stage = panelStage();
    const UsdRenderSettings settings = UsdRenderSettings::Define(stage, SdfPath("/Render/Settings"));
    settings.GetPrim().CreateAttribute(TfToken("npr:width"), SdfValueTypeNames->Float, true).Set(4.0f);
    const UsdAttribute isOn =
        settings.GetPrim().CreateAttribute(TfToken("npr:depthOfField"), SdfValueTypeNames->Bool, true);
    isOn.Set(true);
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render/Settings");
    check(widest(viewport.render(), 30, 50, 100) < 0.6f, "a stage can ask for it");
    settings.CreateDisableDepthOfFieldAttr().Set(true);
    check(widest(viewport.render(), 30, 50, 100) > 0.99f, "USD's own disableDepthOfField wins");
    settings.GetDisableDepthOfFieldAttr().Set(false);
    check(widest(viewport.render(), 30, 50, 100) < 0.6f, "and may change");
    isOn.Set(false);
    check(widest(viewport.render(), 30, 50, 100) > 0.99f, "as may the setting");
}

void testParallel()
{
    UsdStageRefPtr stage = panelStage();
    UsdGeomCamera::Get(stage, kCamera).GetProjectionAttr().Set(UsdGeomTokens->orthographic);
    Viewport viewport(stage, kCamera);
    const Result sharp = viewport.render();
    viewport.set("npr:depthOfField", VtValue(true));
    check(viewport.render().color == sharp.color, "without a perspective nothing is blurred");
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"points", testPoints}, {"lines", testLines}, {"picture", testPicture},   {"covered", testCovered},
        {"paper", testPaper},   {"stage", testStage}, {"parallel", testParallel}, {"unlined", testUnlined},
    };
    const auto found = cases.find(name);
    if (found == cases.end())
    {
        std::printf("no case named '%s'\n", name.c_str());
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
