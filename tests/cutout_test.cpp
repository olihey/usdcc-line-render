// Surfaces that a texture cuts out or makes clear here and there: what is behind their holes, how the texture lies on
// them, and which materials it is read from. First without Hydra, then in pictures.
#include "lines.h"

#include "core/polygon.h"
#include "core/subdivision.h"

#include <pxr/imaging/hio/image.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>

#include <filesystem>
#include <random>

namespace {

using Map = ulr::ClearMap;

// -- without Hydra

// By a function of the place in the texture, from 0 to 1 each way.
std::shared_ptr<const Map> mapOf(int size, const std::function<double(const GfVec2d&)>& value,
                                 std::optional<Map::Cut> cut = Map::Cut(), Map::Layout layout = {})
{
    std::vector<float> values;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            values.push_back(float(value(GfVec2d(x + 0.5, y + 0.5) / size)));
    return std::make_shared<const Map>(size, size, std::move(values), layout, cut);
}

// Any way through any map says what its places say.
void testMap()
{
    std::mt19937 random(7);
    std::uniform_real_distribution<double> part(0.0, 1.0);
    size_t places = 0, wrong = 0, gaps = 0;
    for (int round = 0; round < 400; ++round)
    {
        const int width = 1 + int(part(random) * 9), height = 1 + int(part(random) * 9);
        std::vector<float> values(size_t(width) * size_t(height));
        for (float& value : values)
            value = round % 2 ? float(part(random)) : float(part(random) > 0.5);
        Map::Layout layout;
        for (Map::Wrap& wrap : layout.wrap)
            wrap = Map::Wrap(int(part(random) * 4));
        layout.outside = part(random);
        layout.transform = GfMatrix3d(1 + part(random), part(random), 0, -part(random), 1, 0, part(random), 0.2, 1);
        const Map map(width, height, values, layout,
                      round % 3 ? std::optional<Map::Cut>(Map::Cut{0.4f, 0.25f}) : std::nullopt);
        const int level = int(part(random) * map.levelCount());
        const auto anywhere = [&] { return GfVec2d(part(random) * 5 - 2, part(random) * 5 - 2); };
        const GfVec2d a = anywhere(), b = round % 5 ? anywhere() : a + GfVec2d(round % 2, 1 - round % 2);
        std::vector<Map::Piece> pieces;
        map.cross(a, b, level, &pieces);
        double reached = 0.0;
        for (const Map::Piece& piece : pieces)
        {
            gaps += piece.from != reached || !(piece.from < piece.to) ? 1 : 0;
            reached = piece.to;
        }
        gaps += reached != 1.0 ? 1 : 0;
        for (int i = 0; i < 500; ++i)
        {
            const double t = (i + 0.5) / 500;
            for (const Map::Piece& piece : pieces)
                if (piece.from + 1e-6 < t && t < piece.to - 1e-6)
                {
                    ++places;
                    wrong += map.at(a + (b - a) * t, level) != piece.through ? 1 : 0;
                }
        }
    }
    check(places > 150000 && wrong == 0 && gaps == 0, "a way has what its places have: " + std::to_string(wrong) +
                                                          " of " + std::to_string(places) + " are wrong, " +
                                                          std::to_string(gaps) + " gaps");

    // Values that are right at the cut, as those of a black and white texture often are at half its size.
    size_t splits = 0;
    for (const float beside : {0.0f, 1.0f})
        for (int i = 0; i < 2000; ++i)
        {
            const Map map(5, 1, {beside, beside, 0.5f, beside, beside},
                          {{Map::Wrap::kClamp, Map::Wrap::kClamp}, 0.0, GfMatrix3d(1.0)}, Map::Cut{0.5f, 0.0f});
            std::vector<Map::Piece> pieces;
            const GfVec2d from(0.1 + 0.3 * part(random), part(random)), to(0.6 + 0.3 * part(random), part(random));
            map.cross(from, to, 0, &pieces);
            splits += pieces.size() != 1 ? 1 : 0;
        }
    check(splits == 0, "none is cut for nothing: " + std::to_string(splits) + " of 4000 are");

    std::printf("-- levels\n");
    const auto disc = mapOf(100, [](const GfVec2d& p) { return (p - GfVec2d(0.5)).GetLength() < 0.3 ? 1.0 : 0.0; });
    check(disc->levelCount() == 8, "down to one value");
    check(disc->levelFor(-3.0) == 0 && disc->levelFor(1.5) == 1 && disc->levelFor(HUGE_VAL) == 7 &&
              disc->levelFor(NAN) == 0,
          "each has twice the size of the one before");
    for (int level = 0; level < 4; ++level)
    {
        int inside = 0;
        for (int i = 0; i < 40000; ++i)
            inside += disc->at(GfVec2d(i % 200 + 0.5, i / 200 + 0.5) / 200.0, level) > 0.0f ? 1 : 0;
        check(std::abs(inside / 40000.0 - M_PI * 0.09) < 0.02, "a hole stays as large: " + text(inside / 40000.0));
    }
    check(!mapOf(4, [](const GfVec2d&) { return 0.02; }, std::nullopt)->isClear(), "too little to be seen is none");

    std::printf("-- cut-outs by themselves\n");
    const auto cutOf = [](const std::function<double(const GfVec2d&)>& value) {
        std::vector<float> values;
        for (int i = 0; i < 64 * 64; ++i)
            values.push_back(float(value(GfVec2d(i % 64, i / 64) - GfVec2d(31.5))));
        return Map::findCut(64, 64, values);
    };
    const auto soft = [](const GfVec2d& p, double width) {
        return std::clamp((p.GetLength() - 20.0) / width + 0.5, 0.0, 1.0);
    };
    check(cutOf([&](const GfVec2d& p) { return soft(p, 1.5); }).has_value(), "a leaf with a soft edge");
    const auto pane = cutOf([&](const GfVec2d& p) { return 0.5 + 0.5 * soft(p, 1.5); });
    check(pane && pane->there == 0.5f && std::abs(pane->at - 0.75f) < 1e-6f, "one of glass");
    check(!cutOf([&](const GfVec2d& p) { return soft(p, 30.0); }), "no fog");
    check(!cutOf([](const GfVec2d& p) { return p[0] > 0.0 ? 0.5 : 0.0; }), "no pane with a pattern");
    check(!cutOf([](const GfVec2d& p) { return p[0] > 0.0 ? 1.0 : p[1] > 0.0 ? 0.5 : 0.0; }), "nor one with three");
    check(!cutOf([](const GfVec2d&) { return 0.0; }), "nor nothing at all");
}

// A mesh whose texture coordinates are its x and y.
void checkCoordinates(const std::string& what, const ulr::Mesh& mesh, size_t least)
{
    const GfVec2f* const st = mesh.findCoordinates(TfToken("st"));
    double worst = st ? 0.0 : HUGE_VAL;
    for (size_t t = 0; t < mesh.triangles().size() && st; ++t)
        for (size_t i = 0; i < 3; ++i)
        {
            const GfVec3f& p = mesh.points()[size_t(mesh.triangles()[t][i])];
            worst = std::max(worst, (GfVec2d(st[3 * t + i]) - GfVec2d(p[0], p[1])).GetLength());
        }
    check(worst < 1e-5 && mesh.triangles().size() >= least,
          what + ": " + std::to_string(mesh.triangles().size()) + " triangles, off by " + text(worst));
}

void testCoordinates()
{
    for (const bool leftHanded : {false, true})
    {
        std::printf("-- %s\n", leftHanded ? "left-handed" : "right-handed");
        // A face with a bay, one with three sides, one that is not there and one more.
        ulr::Polygons polygons;
        const VtVec3fArray points{{0, 0, 0}, {3, 0, 0}, {3, 3, 0}, {2, 3, 0}, {2, 1, 0}, {0, 1, 0},
                                  {4, 0, 0}, {4, 3, 0}, {5, 0, 0}, {5, 3, 0}, {6, 0, 0}, {6, 3, 0}};
        polygons.counts = {6, 3, 4, 4};
        polygons.indices = {0, 1, 2, 3, 4, 5, 1, 6, 2, 6, 8, 9, 7, 8, 10, 11, 9};
        polygons.holes = {2};
        polygons.leftHanded = leftHanded;
        ulr::MeshInput input;
        input.points = points;
        std::vector<GfVec3i> corners;
        ulr::triangulate(polygons, points, &input.triangles, &input.triangleFaces, &corners);
        ulr::TextureCoordinates st{TfToken("st"), {}, {}};
        for (const GfVec3i& triangle : corners)
            for (int i = 0; i < 3; ++i)
            {
                const GfVec3f& p = points[size_t(polygons.indices[size_t(triangle[i])])];
                st.corners.push_back(GfVec2f(p[0], p[1]));
            }
        input.coordinates = {st};
        ulr::Mesh mesh;
        mesh.build(input);
        checkCoordinates("polygons", mesh, 7);
    }

    // Even across, so that the surface keeps its x and y, with a peak that makes some faces finer than others.
    std::vector<GfVec3f> points;
    std::vector<int> indices;
    constexpr int kAcross = 6;
    for (int y = 0; y <= kAcross; ++y)
        for (int x = 0; x <= kAcross; ++x)
            points.push_back(GfVec3f(float(x), float(y), x == 2 && y == 3 ? 1.5f : 0.0f));
    for (int y = 0; y < kAcross; ++y)
        for (int x = 0; x < kAcross; ++x)
        {
            const int first = y * (kAcross + 1) + x;
            indices.insert(indices.end(), {first, first + 1, first + kAcross + 2, first + kAcross + 1});
        }
    ulr::Polygons polygons;
    polygons.counts = VtIntArray(size_t(kAcross * kAcross), 4);
    polygons.indices = VtIntArray(indices.begin(), indices.end());
    ulr::MeshInput input;
    input.points = VtVec3fArray(points.begin(), points.end());
    input.smooth = true;
    ulr::triangulate(polygons, input.points, &input.triangles, &input.triangleFaces);
    ulr::TextureCoordinates st{TfToken("st"), {}, {}};
    for (const GfVec3i& triangle : input.triangles)
        for (int i = 0; i < 3; ++i)
            st.corners.push_back(GfVec2f(points[size_t(triangle[i])][0], points[size_t(triangle[i])][1]));
    for (const int index : indices)
        st.faceCorners.push_back(GfVec2f(points[size_t(index)][0], points[size_t(index)][1]));
    input.coordinates = {st};
    PxOsdMeshTopology topology(TfToken("catmullClark"), TfToken("rightHanded"), polygons.counts, polygons.indices);
    topology = topology.WithSubdivTags(PxOsdSubdivTags(TfToken("edgeAndCorner"), TfToken(), TfToken(), TfToken(),
                                                       {}, {}, {}, {}, {}));
    const auto shared = ulr::SubdivisionTopology::create(topology, input);
    ulr::Mesh mesh;
    mesh.setSurface(std::make_shared<ulr::Subdivision>(shared, input));
    for (const double tolerance : {0.0, 0.01, 0.002})
        for (const int level : {0, 1, 3})
        {
            mesh.refine(level, tolerance);
            checkCoordinates("a surface, level " + std::to_string(level) + ", within " + text(tolerance), mesh, 72);
        }
}

// Three units wide at the origin, facing the camera at a distance `y`, with coordinates from 0 to 1.
Object card(const std::string& name, double y, const std::shared_ptr<const Map>& map, int across = 1,
            const GfMatrix4d& transform = GfMatrix4d(1.0))
{
    ulr::MeshInput input = sheet(-1.5, 1.5, -0.5, 2.5, y, across);
    ulr::TextureCoordinates st{TfToken("st"), {}, {}};
    for (const GfVec3i& triangle : input.triangles)
        for (int i = 0; i < 3; ++i)
        {
            const GfVec3f& p = input.points[size_t(triangle[i])];
            st.corners.push_back(GfVec2f((p[0] + 1.5f) / 3.0f, (p[2] + 0.5f) / 3.0f));
        }
    input.coordinates = {st};
    Object result = object(name, input, transform);
    result.map = map;
    return result;
}

// A place in the picture as one on such a card, from 0 to 1 each way.
GfVec2d placeOn(const ulr::Frame& frame, const GfVec2d& pixel, double y, const GfMatrix4d& transform = GfMatrix4d(1.0))
{
    const GfMatrix4d toWorld = (transform * frame.view * frame.projection).GetInverse();
    const auto at = [&](double depth) {
        const GfVec4d p = GfVec4d(2.0 * pixel[0] / kPixels - 1.0, 2.0 * pixel[1] / kPixels - 1.0, depth, 1.0) * toWorld;
        return GfVec3d(p[0], p[1], p[2]) / p[3];
    };
    const GfVec3d a = at(-1.0), b = at(1.0), p = a + (b - a) * ((y - a[1]) / (b[1] - a[1]));
    return GfVec2d((p[0] + 1.5) / 3.0, (p[2] + 0.5) / 3.0);
}

const Object kGrid = [] {
    ulr::MeshInput input = sheet(-1.4, 1.4, -0.4, 2.4, 0.5, 14);
    // Every square of its own: each has all of its lines.
    for (size_t i = 0; i < input.points.size(); ++i)
        input.points[i][1] += float((i / 4 + i / 56) % 2) * 0.01f;
    return object("Grid", input);
}();

// By a function of the place on a card. Where another value is less than a pixel away, the values of a texture between
// the two may say either. Samples may miss what is shorter than the way between two of them.
std::function<int(const GfVec2d&)> asOn(const ulr::Frame& frame, double y, const GfMatrix4d& transform,
                                        const std::function<int(const GfVec2d&)>& level)
{
    return [=](const GfVec2d& pixel) {
        const int here = level(placeOn(frame, pixel, y, transform));
        for (const GfVec2d& aside : {GfVec2d(1, 0), GfVec2d(-1, 0), GfVec2d(0, 1), GfVec2d(0, -1)})
            if (level(placeOn(frame, pixel + aside * (method == "clip" ? 1.0 : 3.0), y, transform)) != here)
                return kAny;
        return here;
    };
}

bool isIn(const GfVec2d& p, double low, double high) { return std::min(p[0], p[1]) > low && std::max(p[0], p[1]) < high; }

void testHole()
{
    // The same hole as a gap between four sheets.
    const auto squareHole = mapOf(512, [](const GfVec2d& p) { return isIn(p, 0.25, 0.75) ? 1.0 : 0.0; });
    const auto level = [](const GfVec2d& p) { return !isIn(p, 0.0, 1.0) ? 0 : isIn(p, 0.25, 0.75) ? 8 : kHidden; };
    for (const bool isParallel : {false, true})
        for (const double turn : {0.0, 60.0})
        {
            std::printf("-- a square hole%s%s\n", isParallel ? ", parallel" : "", turn > 0.0 ? ", from the side" : "");
            const GfMatrix4d transform = turned(GfVec3d(0, 0, 1), turn, GfVec3d(0, -1.6, 0));
            ulr::Frame frame = front(isParallel);
            const std::vector<ulr::Segment> cut = linesOf({kGrid, card("Card", 0, squareHole, 1, transform)}, frame);
            checkLevels("what is behind it shows", of(cut, 0), asOn(frame, 0, transform, level), turn > 0.0 ? 100 : 1000);
            ulr::MeshInput real = sheet(-1.5, 1.5, -0.5, 0.25, 0);
            for (const ulr::MeshInput& other : {sheet(-1.5, 1.5, 1.75, 2.5, 0), sheet(-1.5, -0.75, 0.25, 1.75, 0),
                                                sheet(0.75, 1.5, 0.25, 1.75, 0)})
            {
                const int first = int(real.points.size()), face = int(real.triangles.size());
                for (const GfVec3f& p : other.points)
                    real.points.push_back(p);
                for (const GfVec3i& t : other.triangles)
                {
                    real.triangles.push_back(t + GfVec3i(first));
                    real.triangleFaces.push_back(face);
                }
            }
            checkSame("as much as behind a real one", of(cut, 0), of(linesOf({kGrid, object("Card", real, transform)}, frame), 0),
                      method == "clip" ? 0.1 : 0.3);
            // Seams in the card do not show.
            checkSame("and a card of many squares is no different", of(cut, 0),
                      of(linesOf({kGrid, card("Card", 0, squareHole, 9, transform)}, frame), 0),
                      method == "clip" ? 0.02 : 0.2);
        }

    std::printf("-- not asked for\n");
    ulr::Frame off = front(false);
    off.settings.styles.through.show = false;
    checkSame("it hides all as before", linesOf({kGrid, card("Card", -1, squareHole)}, off),
              linesOf({kGrid, card("Card", -1, nullptr)}, off), 1e-9);

    std::printf("-- too short for a sample\n");
    // A slit about a pixel wide, of which lines across it have a part each.
    ulr::Frame frame = front(true);
    const auto slit = mapOf(512, [](const GfVec2d& p) { return std::abs(p[0] - 0.53) < 0.002 ? 1.0 : 0.0; });
    int found = 0;
    for (const ulr::Segment& segment : of(linesOf({kGrid, card("Card", -1, slit)}, frame), 0))
        found += levelOf(segment) == 8 ? 1 : 0;
    check(method != "clip" || found >= 15, "is seen all the same: " + std::to_string(found));
}

void testCards()
{
    const ulr::Frame frame = front(false);
    const GfMatrix4d none(1.0);
    const auto disc = [](const GfVec2d& center, double radius) {
        return [=](const GfVec2d& p) { return (p - center).GetLength() < radius ? 1.0 : 0.0; };
    };
    std::printf("-- a round hole\n");
    const auto first = disc(GfVec2d(0.4, 0.5), 0.3), second = disc(GfVec2d(0.6, 0.55), 0.25);
    const auto lookThrough = [](const std::function<double(const GfVec2d&)>& hole) {
        return [=](const GfVec2d& p) { return !isIn(p, 0.0, 1.0) ? 0 : hole(p) > 0.5 ? 8 : kHidden; };
    };
    const std::vector<ulr::Segment> one = linesOf({kGrid, card("A", -1, mapOf(512, first))}, frame);
    checkLevels("shows what is behind it", of(one, 0), asOn(frame, -1, none, lookThrough(first)), 1000);
    std::printf("-- two cards\n");
    const std::vector<ulr::Segment> both =
        linesOf({kGrid, card("A", -1, mapOf(512, first)), card("B", -1.5, mapOf(512, second))}, frame);
    checkLevels("only where both have a hole", of(both, 0), [&](const GfVec2d& pixel) {
        const int a = asOn(frame, -1, none, lookThrough(first))(pixel);
        const int b = asOn(frame, -1.5, none, lookThrough(second))(pixel);
        return a == kAny || b == kAny ? kAny : a == kHidden || b == kHidden ? kHidden : std::max(a, b);
    }, 1000);

    std::printf("-- more or less clear\n");
    const auto ramp = mapOf(256, [](const GfVec2d& p) { return p[0]; }, std::nullopt, {{Map::Wrap::kClamp, Map::Wrap::kClamp}, 0.0, GfMatrix3d(1.0)});
    const auto levelOn = [](const GfVec2d& p) {
        const int level = int(std::floor(p[0] * 8.0 + 0.5));
        return !isIn(p, 0.0, 1.0) ? 0 : level == 0 ? kHidden : level;
    };
    const std::vector<ulr::Segment> graded = linesOf({kGrid, card("Ramp", -1, ramp)}, frame);
    checkLevels("in eighths", of(graded, 0), asOn(frame, -1, none, levelOn), 1000);

    std::printf("-- a hole in glass, and glass behind a hole\n");
    const auto glass = mapOf(512, first, Map::Cut{0.5f, 0.5f});
    checkLevels("half of it is left beside the hole", of(linesOf({kGrid, card("Glass", -1, glass)}, frame), 0),
                asOn(frame, -1, none, [&](const GfVec2d& p) { return !isIn(p, 0.0, 1.0) ? 0 : first(p) > 0.5 ? 8 : 4; }),
                1000);

    std::printf("-- a small one\n");
    // So far away that a pixel has eight values, which are noise around a hole and around what is there.
    std::mt19937 random(3);
    const auto noise = mapOf(2048, [&](const GfVec2d& p) {
        const double hole = first(p);
        return random() % 5 == 0 ? 1.0 - hole : hole;
    });
    const std::vector<ulr::Segment> distant =
        linesOf({kGrid, card("Noise", -1, noise)}, frameFrom(GfVec3d(0, -12, 1), GfVec3d(0, 0, 1), true));
    const std::vector<ulr::Segment> clean =
        linesOf({kGrid, card("Clean", -1, mapOf(2048, first))}, frameFrom(GfVec3d(0, -12, 1), GfVec3d(0, 0, 1), true));
    check(of(distant, 0).size() < 3 * of(clean, 0).size(), "is no noise: " + std::to_string(of(distant, 0).size()) + " parts, " +
                                                           std::to_string(of(clean, 0).size()) + " without any");

    std::printf("-- in a mirror\n");
    ulr::Frame behind = frameFrom(GfVec3d(0, -6, 1), GfVec3d(0, 0, 1), true);
    behind.settings.styles.reflection.show = true;
    Object mirror = object("Mirror", sheet(-1.5, 1.5, -0.5, 2.5, 2));
    mirror.isMirror = true;
    // The grid faces the mirror, and the card is between the two.
    const GfMatrix4d toFront = GfMatrix4d().SetTranslate(GfVec3d(0, -20, 0));
    Object grid = kGrid;
    grid.transform = toFront;
    ulr::Frame inside = behind;
    inside.projection = [] {
        GfFrustum frustum;
        frustum.SetOrthographic(-3, 3, -3, 3, 0.1, 40);
        return frustum.ComputeProjectionMatrix();
    }();
    const auto reflected = [&](const std::shared_ptr<const Map>& map) {
        std::vector<ulr::Segment> found;
        for (const ulr::Segment& segment : of(linesOf({grid, mirror, card("Card", -10, map)}, inside), 0))
            if (segment.mirror[0] >= 0)
                found.push_back(segment);
        return found;
    };
    const auto lengthOf = [](const std::vector<ulr::Segment>& segments) {
        double sum = 0.0;
        for (const ulr::Segment& segment : segments)
            sum += double((segment.p[1] - segment.p[0]).GetLength());
        return sum;
    };
    const double open = lengthOf(reflected(mapOf(4, [](const GfVec2d&) { return 1.0; })));
    const double closed = lengthOf(reflected(nullptr)), hole = lengthOf(reflected(mapOf(512, first)));
    check(open > 1000.0 && closed < 0.1 * open && hole > 0.2 * open && hole < 0.4 * open,
          "a hole shows what is behind it there too: " + text(hole) + " of " + text(open) + ", and " + text(closed) +
              " without");
}
// -- in pictures

// Sixteen squares under a card, each under a sixteenth of it. Which of them are to be seen says how a texture lies on it.
constexpr int kAcross = 4;
using Shown = std::function<bool(double u, double v)>;

// The holes of leaf.png: five of its sixteen parts, so that it is not the same when turned or mirrored.
bool isHole(double u, double v)
{
    const int x = int(std::floor(u * kAcross)), y = int(std::floor(v * kAcross));
    return (y == 0 && x < 2) || (y == 1 && x == 0) || (y == 2 && x == 3) || (y == 3 && x == 2);
}

const std::filesystem::path kFolder = std::filesystem::temp_directory_path() / "ulr_cutout";

// A picture of so many channels, 64 pixels wide.
void writeImage(const std::string& name, HioFormat format, const std::function<std::vector<int>(double, double)>& pixel)
{
    constexpr int kWide = 64;
    std::vector<unsigned char> data;
    for (int y = 0; y < kWide; ++y)
        for (int x = 0; x < kWide; ++x)
            for (const int value : pixel((x + 0.5) / kWide, 1.0 - (y + 0.5) / kWide))
                data.push_back(static_cast<unsigned char>(value));
    HioImage::StorageSpec storage;
    storage.width = storage.height = kWide;
    storage.depth = 1;
    storage.format = format;
    storage.flipped = false;
    storage.data = data.data();
    const HioImageSharedPtr image = HioImage::OpenForWriting((kFolder / name).string());
    check(image && image->Write(storage), "wrote " + name);
}

void writeImages(const std::string& of)
{
    std::filesystem::create_directories(kFolder);
    writeImage(of + "leaf.png", HioFormatUNorm8Vec4srgb, [](double u, double v) {
        return std::vector<int>{0, 200, 0, isHole(u, v) ? 0 : 255};
    });
    writeImage(of + "mask.png", HioFormatUNorm8, [](double u, double v) { return std::vector<int>{isHole(u, v) ? 0 : 255}; });
    // Each of its colors is a mask of its own.
    writeImage(of + "colors.png", HioFormatUNorm8Vec3srgb, [](double u, double v) {
        return std::vector<int>{u < 0.5 ? 0 : 255, v < 0.5 ? 0 : 255, isHole(u, v) ? 255 : 0};
    });
    // In sRGB it is 0.5 where a number is 188, and 0.74 where one takes it as it is.
    writeImage(of + "grey.png", HioFormatUNorm8Vec3srgb, [](double, double) { return std::vector<int>{188, 188, 188}; });
}

// A scene with a card of one or more faces, whose material is `look`.
std::string sceneWith(const std::string& look, const std::string& mesh, const std::string& bound = "Look")
{
    std::string text = R"(#usda 1.0
def Camera "Camera"
{
    token projection = "orthographic"
    float horizontalAperture = 100
    float verticalAperture = 100
    float2 clippingRange = (1, 21)
    double3 xformOp:translate = (0, 0, 10)
    uniform token[] xformOpOrder = ["xformOp:translate"]
}
def Mesh "Squares"
{
    uniform token subdivisionScheme = "none"
    int[] faceVertexCounts = [4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4]
    int[] faceVertexIndices = [)";
    std::string points;
    for (int i = 0; i < 16; ++i)
        for (int k = 0; k < 4; ++k)
        {
            text += (i + k ? ", " : "") + std::to_string(4 * i + k);
            const double x = i % 4 * 2 - 3 + (k == 1 || k == 2 ? 0.5 : -0.5), y = i / 4 * 2 - 3 + (k > 1 ? 0.5 : -0.5);
            points += (i + k ? ", (" : "(") + std::to_string(x) + ", " + std::to_string(y) + ", 0)";
        }
    return text + "]\n    point3f[] points = [" + points + "]\n}\ndef Mesh \"Card\" (\n    prepend apiSchemas = " +
           "[\"MaterialBindingAPI\"]\n)\n{\n    rel material:binding = </" + bound + ">\n" + mesh + "\n}\n" + look;
}

const char* const kCard = R"(    uniform token subdivisionScheme = "none"
    point3f[] points = [(-4, -4, 1), (4, -4, 1), (4, 4, 1), (-4, 4, 1)]
    int[] faceVertexCounts = [4]
    int[] faceVertexIndices = [0, 1, 2, 3]
    texCoord2f[] primvars:st = [(0, 0), (1, 0), (1, 1), (0, 1)] (
        interpolation = "vertex"
    )
)";

std::string node(const std::string& name, const std::string& id, const std::string& inputs, const std::string& output)
{
    return "    def Shader \"" + name + "\"\n    {\n        uniform token info:id = \"" + id + "\"\n        " + inputs +
           "\n        " + output + "\n    }\n";
}

// Pieces of a material. A connection to a node is written as <node.output>.
std::string link(const std::string& type, const std::string& name, const std::string& to)
{
    const size_t dot = to.find('.');
    return type + " inputs:" + name + ".connect = </Look/" + to.substr(0, dot) + ".outputs:" + to.substr(dot + 1) + ">\n        ";
}

std::string file(const std::string& name, const std::string& space = "")
{
    return "asset inputs:file = @" + (kFolder / name).generic_string() + "@" +
           (space.empty() ? "" : " (\n            colorSpace = \"" + space + "\"\n        )") + "\n        ";
}

std::string material(const std::string& nodes, const std::string& surface, bool isMaterialX = false)
{
    return std::string("def Material \"Look\"\n{\n    token outputs:") + (isMaterialX ? "mtlx:" : "") +
           "surface.connect = </Look/Surface.outputs:out>\n" + nodes +
           node("Surface", isMaterialX ? "ND_standard_surface_surfaceshader" : "UsdPreviewSurface", surface,
                "token outputs:out") +
           "}\n";
}

const std::string kReader = node("St", "UsdPrimvarReader_float2", "string inputs:varname = \"st\"", "float2 outputs:result");

// The usual one: the opacity is that of a UsdUVTexture.
std::string preview(const std::string& texture, const std::string& output = "a", const std::string& more = "",
                    const std::string& between = kReader, const std::string& coordinates = "St.result")
{
    return material(between + node("Texture", "UsdUVTexture", texture + link("float2", "st", coordinates),
                                   "float outputs:" + output),
                    link("float", "opacity", "Texture." + output) + more);
}

// Which of the squares are seen, a row after the other from below, and how strong. Nothing else lies there.
std::string shownIn(const Result& result, double strength)
{
    std::string shown;
    for (int y = 0; y < kAcross; ++y)
        for (int x = 0; x < kAcross; ++x)
        {
            // Around the middle of its left side.
            const float alpha = result.color[4 * at(100 + 20 * (x * 2 - 3) - 10, 100 + 20 * (y * 2 - 3)) + 3];
            shown += std::abs(double(alpha) - strength) < 0.03 ? '#' : alpha < 0.03f ? '.' : '?';
        }
    return shown;
}

std::string expectedOf(const Shown& shown)
{
    std::string expected;
    for (int y = 0; y < kAcross; ++y)
        for (int x = 0; x < kAcross; ++x)
            expected += shown((x + 0.25) / kAcross, (y + 0.5) / kAcross) ? '#' : '.';
    return expected;
}

class Picture
{
public:
    explicit Picture(const std::string& text) : layer(SdfLayer::CreateAnonymous(".usda"))
    {
        check(layer->ImportFromString(text), "a scene");
        stage = UsdStage::Open(layer);
        viewport = std::make_unique<Viewport>(stage, SdfPath("/Camera"));
        viewport->set("line:width", VtValue(3.0f));
        viewport->set("line:through:show", VtValue(true));
    }
    void expect(const std::string& what, const Shown& shown, double strength = 1.0)
    {
        const std::string found = shownIn(viewport->render(), strength), expected = expectedOf(shown);
        check(found == expected, what + ": " + found + (found == expected ? "" : " and not " + expected));
    }

    SdfLayerRefPtr layer;
    UsdStageRefPtr stage;
    std::unique_ptr<Viewport> viewport;
};

const Shown kNone = [](double, double) { return false; };
const Shown kAll = [](double, double) { return true; };

struct Look
{
    std::string what, text;
    Shown shown;
    double strength = 1.0;
};

void expect(const std::vector<Look>& looks)
{
    for (const Look& look : looks)
        Picture(sceneWith(look.text, kCard)).expect(look.what, look.shown, look.strength);
}

void testPreview()
{
    writeImages("p_");
    const std::string leaf = file("p_leaf.png"), mask = file("p_mask.png"), colors = file("p_colors.png");
    const std::string white = "token inputs:sourceColorSpace = \"raw\"\n        ";
    const auto transform = [](const std::string& values) {
        return kReader + node("Transform", "UsdTransform2d", link("float2", "in", "St.result") + values,
                              "float2 outputs:result");
    };
    const auto wrap = [&](const std::string& how) {
        return "token inputs:wrapS = \"" + how + "\"\n        token inputs:wrapT = \"" + how + "\"\n        ";
    };
    const std::string twice = transform("float2 inputs:scale = (2, 2)");
    expect({
        {"the alpha of a texture", preview(leaf), isHole},
        {"a texture of one channel", preview(mask, "r"), isHole},
        {"its red", preview(colors, "r"), [](double u, double) { return u < 0.5; }},
        {"its green", preview(colors, "g"), [](double, double v) { return v < 0.5; }},
        {"an alpha that it has not", preview(colors), kNone},
        {"turned over", preview(colors + "float4 inputs:scale = (1, 1, -1, 1)\n        float4 inputs:bias = (0, 0, 1, 0)\n        ", "b"),
         isHole},
        {"grey as numbers", preview(file("p_grey.png") + white, "r"), kAll, 0.25},
        {"grey as sRGB", preview(file("p_grey.png"), "r"), kAll, 0.5},
        {"above a threshold", preview(file("p_grey.png") + white, "r", "float inputs:opacityThreshold = 0.6"), kNone},
        {"below one", preview(file("p_grey.png") + white, "r", "float inputs:opacityThreshold = 0.8"), kAll},
        {"by a threshold", preview(leaf, "a", "float inputs:opacityThreshold = 0.1"), isHole},
        {"repeated", preview(leaf + wrap("repeat"), "a", "", twice, "Transform.result"),
         [](double u, double v) { return isHole(std::fmod(2 * u, 1.0), std::fmod(2 * v, 1.0)); }},
        {"clamped", preview(colors + wrap("clamp"), "r", "", twice, "Transform.result"),
         [](double u, double) { return u < 0.25; }},
        {"not there beyond its borders", preview(leaf + wrap("black"), "a", "", twice, "Transform.result"),
         [](double u, double v) { return u > 0.5 || v > 0.5 || isHole(2 * u, 2 * v); }},
        {"nor if nothing says so", preview(leaf, "a", "", twice, "Transform.result"),
         [](double u, double v) { return u > 0.5 || v > 0.5 || isHole(2 * u, 2 * v); }},
        {"turned by a quarter",
         preview(leaf, "a", "", transform("float inputs:rotation = 90\n        float2 inputs:translation = (1, 0)"),
                 "Transform.result"),
         [](double u, double v) { return isHole(1.0 - v, u); }},
        {"a file that is not there", preview(file("nothing.png")), kNone},
        {"tiles", preview(file("p_leaf.<UDIM>.png")), kNone},
        {"no coordinates", material(node("Texture", "UsdUVTexture", leaf, "float outputs:a"),
                                    link("float", "opacity", "Texture.a")),
         kNone},
        {"some that the mesh has not",
         preview(leaf, "a", "", node("St", "UsdPrimvarReader_float2", "string inputs:varname = \"other\"",
                                     "float2 outputs:result")),
         kNone},
    });
    Picture half(sceneWith(preview(leaf + "float4 inputs:scale = (1, 1, 1, 0.5)\n        "), kCard));
    const Result result = half.viewport->render();
    const std::string holes = shownIn(result, 1.0), rest = shownIn(result, 0.5);
    check(holes == "##??#??????#??#?" && rest == "??##?######?##?#", "half of it beside its holes: " + holes);
}

void testMaterialX()
{
    writeImages("m_");
    const std::string reader = node("St", "ND_geompropvalue_vector2", "string inputs:geomprop = \"st\"", "float2 outputs:out");
    const std::string by = link("float2", "texcoord", "St.out");
    const auto surface = [](const std::string& nodes, const std::string& inputs) { return material(nodes, inputs, true); };
    const std::string spread = node("Three", "ND_convert_float_color3", link("float", "in", "Image.out"), "color3f outputs:out");
    const std::string opacity = link("color3f", "opacity", "Three.out");
    const std::string image = reader + node("Image", "ND_image_float", file("m_mask.png") + by, "float outputs:out");
    const auto placed = [&](const std::string& values) {
        return reader + node("Place", "ND_place2d_vector2", by + values, "float2 outputs:out") +
               node("Image", "ND_image_float", file("m_mask.png") + link("float2", "texcoord", "Place.out"),
                    "float outputs:out") + spread;
    };
    expect({
        {"an image", surface(image + spread, opacity), isHole},
        {"without coordinates it is st",
         surface(node("Image", "ND_image_float", file("m_mask.png"), "float outputs:out") + spread, opacity), isHole},
        {"a tiled one",
         surface(reader + node("Image", "ND_tiledimage_float",
                               file("m_mask.png") + by + "float2 inputs:uvtiling = (2, 1)", "float outputs:out") + spread,
                 opacity),
         [](double u, double v) { return isHole(std::fmod(2 * u, 1.0), v); }},
        {"one color of it",
         surface(reader + node("Image", "ND_image_color3", file("m_colors.png", "srgb_texture") + by, "color3f outputs:out") +
                     node("One", "ND_separate3_color3", link("color3f", "in", "Image.out"), "float outputs:outg") +
                     node("Three", "ND_convert_float_color3", link("float", "in", "One.outg"), "color3f outputs:out"),
                 opacity),
         [](double, double v) { return v < 0.5; }},
        {"the last of its numbers",
         surface(reader + node("Image", "ND_image_color4", file("m_leaf.png", "srgb_texture") + by, "color4f outputs:out") +
                     node("One", "ND_extract_color4", link("color4f", "in", "Image.out") + "int inputs:index = 3",
                          "float outputs:out") +
                     node("Three", "ND_convert_float_color3", link("float", "in", "One.out"), "color3f outputs:out"),
                 opacity),
         isHole},
        {"turned over",
         surface(image + node("Not", "ND_invert_float", link("float", "in", "Image.out"), "float outputs:out") +
                     node("Three", "ND_convert_float_color3", link("float", "in", "Not.out"), "color3f outputs:out"),
                 opacity),
         [](double u, double v) { return !isHole(u, v); }},
        {"grey in sRGB",
         surface(reader + node("Image", "ND_image_color3", file("m_grey.png", "srgb_texture") + by, "color3f outputs:out"),
                 link("color3f", "opacity", "Image.out")),
         kAll, 0.5},
        {"half of it, by a node",
         surface(reader + node("Image", "ND_image_color3", file("m_grey.png", "srgb_texture") + by, "color3f outputs:out") +
                     node("Half", "ND_multiply_color3FA", link("color3f", "in1", "Image.out") + "float inputs:in2 = 0.5",
                          "color3f outputs:out"),
                 link("color3f", "opacity", "Half.out")),
         kAll, 0.75},
        {"glass in a frame",
         surface(image + node("Not", "ND_invert_float", link("float", "in", "Image.out"), "float outputs:out"),
                 link("float", "transmission", "Not.out") + "color3f inputs:transmission_color = (0.5, 0.5, 0.5)"),
         isHole, 0.5},
        {"half the size",
         surface(placed("float2 inputs:scale = (0.5, 1)"), opacity),
         [](double u, double v) { return isHole(std::fmod(2 * u, 1.0), v); }},
        {"moved", surface(placed("float2 inputs:offset = (0.25, 0)"), opacity),
         [](double u, double v) { return isHole(std::fmod(u + 0.75, 1.0), v); }},
        {"turned around its middle",
         surface(placed("float2 inputs:pivot = (0.5, 0.5)\n        float inputs:rotate = 90"), opacity),
         [](double u, double v) { return isHole(v, 1.0 - u); }},
        {"a pattern without a texture",
         surface(reader + node("Image", "ND_noise2d_float", by, "float outputs:out") + spread, opacity), kNone},
        {"a number by way of a node",
         surface(node("Image", "ND_constant_float", "float inputs:value = 0.25", "float outputs:out") + spread, opacity),
         kAll, 0.75},
    });
}

void testMeshes()
{
    writeImages("g_");
    const std::string look = preview(file("g_leaf.png"));
    const auto mesh = [](const std::string& scheme, const std::string& counts, const std::string& indices,
                         const std::string& st, const std::string& how, const std::string& more = "") {
        return "    uniform token subdivisionScheme = \"" + scheme + "\"\n    point3f[] points = [(-4, -4, 1), (4, -4, 1), " +
               "(4, 4, 1), (-4, 4, 1)]\n    int[] faceVertexCounts = [" + counts + "]\n    int[] faceVertexIndices = [" +
               indices + "]\n    texCoord2f[] primvars:st = [" + st + "] (\n        interpolation = \"" + how +
               "\"\n    )\n" + more;
    };
    const std::string all = "(0, 0), (1, 0), (1, 1), (0, 1)";
    const auto with = [&](const std::string& text) { return sceneWith(look, text); };
    Picture(with(mesh("none", "4", "0, 1, 2, 3", all, "faceVarying"))).expect("for each corner of a face", isHole);
    Picture(with(mesh("none", "4", "0, 1, 2, 3", all, "varying"))).expect("for each point", isHole);
    Picture(with(mesh("none", "3, 3", "2, 3, 0, 0, 1, 2", "(1, 1), (0, 1), (0, 0), (0, 0), (1, 0), (1, 1)",
                      "faceVarying"))).expect("two triangles", isHole);
    Picture(with(mesh("none", "3, 3", "0, 1, 2, 0, 2, 3", "(0.1, 0.1), (0.9, 0.1)", "uniform")))
        .expect("one for a face: a hole and none", [](double u, double v) { return u > v; });
    Picture(with(mesh("none", "4", "0, 1, 2, 3", "(0.1, 0.1)", "constant"))).expect("one for all", kAll);
    Picture(with(mesh("none", "4", "0, 1, 2, 3", "(0, 0), (1, 0)", "vertex"))).expect("too few", kNone);
    Picture(with(mesh("none", "4", "0, 3, 2, 1", "(0, 0), (0, 1), (1, 1), (1, 0)", "faceVarying",
                      "    uniform token orientation = \"leftHanded\"\n"))).expect("left-handed", isHole);
    const std::string sharp = "    int[] cornerIndices = [0, 1, 2, 3]\n    float[] cornerSharpnesses = [10, 10, 10, 10]\n";
    Picture(with(mesh("catmullClark", "4", "0, 1, 2, 3", all, "faceVarying", sharp))).expect("a surface", isHole);
    Picture(with(mesh("catmullClark", "4", "0, 3, 2, 1", "(0, 0), (0, 1), (1, 1), (1, 0)", "faceVarying",
                      sharp + "    uniform token orientation = \"leftHanded\"\n"))).expect("a left-handed one", isHole);
    // With indices of its own, as most files have them.
    Picture(with(mesh("none", "4", "0, 1, 2, 3", "(1, 1), (0, 1), (0, 0), (1, 0)", "faceVarying",
                      "    int[] primvars:st:indices = [2, 3, 0, 1]\n"))).expect("by indices", isHole);

    std::printf("-- parts of a mesh\n");
    Picture parts(with(mesh("none", "3, 3", "0, 1, 2, 0, 2, 3", "(0, 0), (1, 0), (1, 1), (0, 0), (1, 1), (0, 1)",
                            "faceVarying", R"(    uniform token subsetFamily:materialBind:familyType = "nonOverlapping"
    def GeomSubset "Lower" (
        prepend apiSchemas = ["MaterialBindingAPI"]
    )
    {
        uniform token elementType = "face"
        uniform token familyName = "materialBind"
        int[] indices = [0]
        rel material:binding = </Look>
    }
    rel material:binding = </None>
)")));
    // The squares on the line between them are at their upper left corner in one and at the lower right in the other.
    const std::string found = shownIn(parts.viewport->render(), 1.0);
    check(found[1] == '#' && found[11] == '#' && found[4] == '.' && found[14] == '.', "only one has it: " + found);

    std::printf("-- instances\n");
    std::string card = mesh("none", "4", "0, 1, 2, 3", all, "vertex");
    std::string text = sceneWith(look, card);
    const std::string name = "def Mesh \"Card\" (";
    text.replace(text.find(name), name.size(), R"(def Xform "Copy" (
    instanceable = true
    references = </Original>
)
{
}
class Xform "Original"
{
def Mesh "Card" ()");
    text.replace(text.find("\n}\ndef Material"), 2, "\n}\n}");
    Picture(text).expect("an instance", isHole);
}

void testChanges()
{
    writeImages("c_");
    Picture picture(sceneWith(preview(file("c_leaf.png"), "a", "float inputs:opacityThreshold = 0"), kCard));
    picture.expect("at first", isHole);
    const auto attribute = [&](const char* path) { return picture.stage->GetAttributeAtPath(SdfPath(path)); };
    attribute("/Look/Texture.inputs:file").Set(SdfAssetPath((kFolder / "c_mask.png").string()));
    picture.expect("another texture, without an alpha", kNone);
    attribute("/Look/Texture.inputs:file").Set(SdfAssetPath((kFolder / "c_leaf.png").string()));
    attribute("/Card.primvars:st").Set(VtVec2fArray{{1, 0}, {0, 0}, {0, 1}, {1, 1}});
    picture.expect("other coordinates", [](double u, double v) { return isHole(1.0 - u, v); });
    // A mesh that was read without these.
    UsdGeomPrimvarsAPI(picture.stage->GetPrimAtPath(SdfPath("/Card")))
        .CreatePrimvar(TfToken("second"), SdfValueTypeNames->TexCoord2fArray, UsdGeomTokens->vertex)
        .Set(VtVec2fArray{{0, 0}, {1, 0}, {1, 1}, {0, 1}});
    picture.expect("some that nothing asks for", [](double u, double v) { return isHole(1.0 - u, v); });
    attribute("/Look/St.inputs:varname").Set(std::string("second"));
    picture.expect("until the material does", isHole);
    attribute("/Look/Surface.inputs:opacityThreshold").Set(1.5f);
    picture.expect("a threshold above all", kAll);
    attribute("/Look/Surface.inputs:opacityThreshold").Set(0.5f);
    picture.viewport->set("line:through:show", VtValue(false));
    picture.expect("not asked for", kNone);
    picture.viewport->set("line:through:show", VtValue(true));
    picture.expect("and again", isHole);
    UsdGeomPrimvarsAPI(picture.stage->GetPrimAtPath(SdfPath("/Card")))
        .CreatePrimvar(TfToken("line:transmission"), SdfValueTypeNames->Float, UsdGeomTokens->constant)
        .Set(0.5f);
    picture.expect("a mesh decides whatever its material is", kAll, 0.5);
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"map", testMap},         {"coordinates", testCoordinates}, {"hole", testHole},     {"cards", testCards},
        {"preview", testPreview}, {"materialx", testMaterialX},     {"meshes", testMeshes}, {"changes", testChanges},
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
