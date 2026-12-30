// Surfaces that a texture cuts out or makes clear here and there: what is behind their holes, how the texture lies on
// them, and which materials it is read from. First without Hydra, then in pictures.
#include "lines.h"

#include "core/polygon.h"
#include "core/subdivision.h"

#include <pxr/imaging/hio/image.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <random>

namespace {

using Map = usdcc_npr::ClearMap;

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

// The border of a cut-out is where any way over it goes from what is there to a hole.
void testTrace()
{
    std::mt19937 random(11);
    std::uniform_real_distribution<double> part(0.0, 1.0);
    size_t changes = 0, missed = 0, sides = 0, wrong = 0, open = 0;
    double worst = 0.0;
    for (int round = 0; round < 300; ++round)
    {
        const int width = 1 + int(part(random) * 12), height = 1 + int(part(random) * 12);
        std::vector<float> values(size_t(width) * size_t(height));
        for (float& value : values)
            value = round % 2 ? float(part(random)) : float(part(random) > 0.5);
        Map::Layout layout;
        for (Map::Wrap& wrap : layout.wrap)
            wrap = Map::Wrap(int(part(random) * 4));
        layout.outside = round % 3 ? 1.0 : 0.0;
        layout.transform = GfMatrix3d(1 + part(random), part(random), 0, -part(random), 1, 0, part(random), 0.2, 1);
        const Map map(width, height, values, layout, Map::Cut{0.45f, 0.0f});
        const int level = int(part(random) * std::min(map.levelCount(), 2));
        const auto anywhere = [&] { return GfVec2d(part(random) * 3 - 1, part(random) * 3 - 1); };
        const GfVec2d corners[3] = {anywhere(), anywhere(), anywhere()};
        const auto placeOf = [&](const GfVec2d& point) {
            return corners[0] * (1.0 - point[0] - point[1]) + corners[1] * point[0] + corners[2] * point[1];
        };
        // How far each corner is from the side across from it, in values.
        const double lengths[3] = {map.lengthOf(corners[1], corners[2], level),
                                   map.lengthOf(corners[2], corners[0], level),
                                   map.lengthOf(corners[0], corners[1], level)};
        const double half = 0.5 * (lengths[0] + lengths[1] + lengths[2]);
        const double area = std::sqrt(
            std::max(half * (half - lengths[0]) * (half - lengths[1]) * (half - lengths[2]), 0.0));
        const double heights[3] = {2.0 * area / lengths[0], 2.0 * area / lengths[1], 2.0 * area / lengths[2]};
        // In a triangle without a width everything runs along its sides.
        if (std::min({heights[0], heights[1], heights[2]}) < 0.01)
            continue;
        std::vector<Map::Trace> traces;
        map.trace(corners, level, 8, &traces);
        std::vector<std::array<GfVec2d, 2>> lines;
        for (const Map::Trace& trace : traces)
        {
            for (size_t i = 0; i + (trace.closed ? 0 : 1) < trace.points.size(); ++i)
                lines.push_back({trace.points[i], trace.points[(i + 1) % trace.points.size()]});
            // What does not go round ends at a side of the triangle.
            for (const GfVec2d& end : {trace.points.front(), trace.points.back()})
                open += !trace.closed && std::min({end[0], end[1], 1.0 - end[0] - end[1]}) > 1e-7 &&
                                std::min({map.lengthOf(placeOf(end), placeOf(GfVec2d(0.0, end[1])), level),
                                          map.lengthOf(placeOf(end), placeOf(GfVec2d(end[0], 0.0)), level),
                                          map.lengthOf(placeOf(end), placeOf(GfVec2d(1.0 - end[1], end[1])), level)}) > 0.01
                            ? 1
                            : 0;
        }
        // In parts of the triangle, which is no larger than some values.
        const auto distanceTo = [&](const GfVec2d& p) {
            double least = HUGE_VAL;
            for (const auto& [a, b] : lines)
            {
                const GfVec2d way = b - a;
                const double t = GfDot(way, way) > 0.0 ? std::clamp(GfDot(p - a, way) / GfDot(way, way), 0.0, 1.0) : 0.0;
                least = std::min(least, map.lengthOf(placeOf(p), placeOf(a + way * t), level));
            }
            return least;
        };
        std::vector<Map::Piece> pieces;
        for (int i = 0; i < 20; ++i)
        {
            const auto inside = [&] {
                const double u = part(random), v = part(random);
                return u + v < 1.0 ? GfVec2d(u, v) : GfVec2d(1.0 - u, 1.0 - v);
            };
            const GfVec2d a = inside(), b = inside();
            map.cross(placeOf(a), placeOf(b), level, &pieces);
            for (size_t k = 0; k + 1 < pieces.size(); ++k)
            {
                const GfVec2d place = a + (b - a) * pieces[k].to;
                // What runs along a side is left to the edge there, and a slit too thin to be seen has no border.
                const double toSide = std::min({(1.0 - place[0] - place[1]) * heights[0], place[0] * heights[1],
                                                place[1] * heights[2]});
                const double before = k > 0 ? pieces[k].to - pieces[k].from : 1.0;
                const double after = k + 2 < pieces.size() ? pieces[k + 1].to - pieces[k + 1].from : 1.0;
                if (toSide < 2e-3 || std::min(before, after) * map.lengthOf(placeOf(a), placeOf(b), level) < 0.01)
                    continue;
                const double distance = distanceTo(place);
                ++changes;
                missed += distance > 0.15 ? 1 : 0;
                worst = std::max(worst, distance);
            }
        }
        // At half the size a value may be right at the cut, with holes on both sides. That is a line without a width.
        if (level > 0)
            continue;
        for (const auto& [a, b] : lines)
        {
            // A short way across its middle.
            const GfVec2d from = placeOf(a), to = placeOf(b), middle = (from + to) * 0.5;
            const double length = map.lengthOf(from, to, level);
            if (length < 0.05)
                continue;
            const GfVec2d aside = GfVec2d(from[1] - to[1], to[0] - from[0]) / length * 0.1;
            ++sides;
            map.cross(middle + aside, middle - aside, level, &pieces);
            wrong += pieces.size() == 1 ? 1 : 0;
        }
    }
    check(changes > 5000 && missed == 0, "no way crosses a border that is not traced: " + std::to_string(missed) +
                                             " of " + std::to_string(changes) + ", off by " + text(worst));
    check(sides > 5000 && wrong == 0, "and none is traced where there is no border: " + std::to_string(wrong) + " of " +
                                          std::to_string(sides));
    check(open == 0, "none ends within a triangle: " + std::to_string(open));
}

// A mesh whose texture coordinates are its x and y.
void checkCoordinates(const std::string& what, const usdcc_npr::Mesh& mesh, size_t least)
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
        usdcc_npr::Polygons polygons;
        const VtVec3fArray points{{0, 0, 0}, {3, 0, 0}, {3, 3, 0}, {2, 3, 0}, {2, 1, 0}, {0, 1, 0},
                                  {4, 0, 0}, {4, 3, 0}, {5, 0, 0}, {5, 3, 0}, {6, 0, 0}, {6, 3, 0}};
        polygons.counts = {6, 3, 4, 4};
        polygons.indices = {0, 1, 2, 3, 4, 5, 1, 6, 2, 6, 8, 9, 7, 8, 10, 11, 9};
        polygons.holes = {2};
        polygons.leftHanded = leftHanded;
        usdcc_npr::MeshInput input;
        input.points = points;
        std::vector<GfVec3i> corners;
        usdcc_npr::triangulate(polygons, points, &input.triangles, &input.triangleFaces, &corners);
        usdcc_npr::TextureCoordinates st{TfToken("st"), {}, {}};
        for (const GfVec3i& triangle : corners)
            for (int i = 0; i < 3; ++i)
            {
                const GfVec3f& p = points[size_t(polygons.indices[size_t(triangle[i])])];
                st.corners.push_back(GfVec2f(p[0], p[1]));
            }
        input.coordinates = {st};
        usdcc_npr::Mesh mesh;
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
    usdcc_npr::Polygons polygons;
    polygons.counts = VtIntArray(size_t(kAcross * kAcross), 4);
    polygons.indices = VtIntArray(indices.begin(), indices.end());
    usdcc_npr::MeshInput input;
    input.points = VtVec3fArray(points.begin(), points.end());
    input.smooth = true;
    usdcc_npr::triangulate(polygons, input.points, &input.triangles, &input.triangleFaces);
    usdcc_npr::TextureCoordinates st{TfToken("st"), {}, {}};
    for (const GfVec3i& triangle : input.triangles)
        for (int i = 0; i < 3; ++i)
            st.corners.push_back(GfVec2f(points[size_t(triangle[i])][0], points[size_t(triangle[i])][1]));
    for (const int index : indices)
        st.faceCorners.push_back(GfVec2f(points[size_t(index)][0], points[size_t(index)][1]));
    input.coordinates = {st};
    PxOsdMeshTopology topology(TfToken("catmullClark"), TfToken("rightHanded"), polygons.counts, polygons.indices);
    topology = topology.WithSubdivTags(PxOsdSubdivTags(TfToken("edgeAndCorner"), TfToken(), TfToken(), TfToken(),
                                                       {}, {}, {}, {}, {}));
    const auto shared = usdcc_npr::SubdivisionTopology::create(topology, input);
    usdcc_npr::Mesh mesh;
    mesh.setSurface(std::make_shared<usdcc_npr::Subdivision>(shared, input));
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
    usdcc_npr::MeshInput input = sheet(-1.5, 1.5, -0.5, 2.5, y, across);
    usdcc_npr::TextureCoordinates st{TfToken("st"), {}, {}};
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
GfVec2d placeOn(const usdcc_npr::Frame& frame, const GfVec2d& pixel, double y,
                const GfMatrix4d& transform = GfMatrix4d(1.0))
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
    usdcc_npr::MeshInput input = sheet(-1.4, 1.4, -0.4, 2.4, 0.5, 14);
    // Every square of its own: each has all of its lines.
    for (size_t i = 0; i < input.points.size(); ++i)
        input.points[i][1] += float((i / 4 + i / 56) % 2) * 0.01f;
    return object("Grid", input);
}();

// By a function of the place on a card. Where another value is less than a pixel away, the values of a texture between
// the two may say either. Samples may miss what is shorter than the way between two of them.
std::function<int(const GfVec2d&)> asOn(const usdcc_npr::Frame& frame, double y, const GfMatrix4d& transform,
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

bool isIn(const GfVec2d& p, double low, double high)
{
    return std::min(p[0], p[1]) > low && std::max(p[0], p[1]) < high;
}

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
            usdcc_npr::Frame frame = front(isParallel);
            const std::vector<usdcc_npr::Segment> cut =
                linesOf({kGrid, card("Card", 0, squareHole, 1, transform)}, frame);
            checkLevels("what is behind it shows", of(cut, 0), asOn(frame, 0, transform, level),
                        turn > 0.0 ? 100 : 1000);
            usdcc_npr::MeshInput real = sheet(-1.5, 1.5, -0.5, 0.25, 0);
            for (const usdcc_npr::MeshInput& other :
                 {sheet(-1.5, 1.5, 1.75, 2.5, 0), sheet(-1.5, -0.75, 0.25, 1.75, 0), sheet(0.75, 1.5, 0.25, 1.75, 0)})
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
            checkSame("as much as behind a real one", of(cut, 0),
                      of(linesOf({kGrid, object("Card", real, transform)}, frame), 0),
                      method == "clip" ? 0.1 : 0.3);
            // The border of the hole is a line, as that of the sheets is, whose seams are not.
            usdcc_npr::MeshInput rim = sheet(-1.5, 1.5, -0.5, 2.5, 0);
            rim.points.insert(rim.points.end(), {GfVec3f(-0.75f, 0, 0.25f), GfVec3f(0.75f, 0, 0.25f),
                                                 GfVec3f(0.75f, 0, 1.75f), GfVec3f(-0.75f, 0, 1.75f)});
            rim.triangles.clear();
            rim.triangleFaces.clear();
            for (int i = 0; i < 4; ++i)
            {
                // As sheet() has its corners.
                const auto cornerAt = [&](double x, double z) {
                    for (int k = 0; k < 4; ++k)
                        if (rim.points[size_t(k)] == GfVec3f(float(x), 0, float(z)))
                            return k;
                    return -1;
                };
                const int outer[4] = {cornerAt(-1.5, -0.5), cornerAt(1.5, -0.5), cornerAt(1.5, 2.5), cornerAt(-1.5, 2.5)};
                const int next = (i + 1) % 4;
                rim.triangles.push_back(GfVec3i(outer[i], outer[next], 4 + next));
                rim.triangles.push_back(GfVec3i(outer[i], 4 + next, 4 + i));
                rim.triangleFaces.insert(rim.triangleFaces.end(), {0, 0});
            }
            checkSame("its border is a line", of(cut, 1),
                      of(linesOf({kGrid, object("Rim", rim, transform)}, frame), 1), 0.5);
            // Seams in the card do not show.
            checkSame("and a card of many squares is no different", of(cut, 0),
                      of(linesOf({kGrid, card("Card", 0, squareHole, 9, transform)}, frame), 0),
                      method == "clip" ? 0.02 : 0.2);
            // Its squares meet right at the border of the hole here.
            checkSame("nor are its own lines", of(cut, 1),
                      of(linesOf({kGrid, card("Card", 0, squareHole, 4, transform)}, frame), 1),
                      0.25);
        }

    std::printf("-- not asked for\n");
    usdcc_npr::Frame off = front(false);
    off.settings.styles.through.show = false;
    checkSame("it hides all as before", linesOf({kGrid, card("Card", -1, squareHole)}, off),
              linesOf({kGrid, card("Card", -1, nullptr)}, off), 1e-9);

    std::printf("-- too short for a sample\n");
    // A slit about a pixel wide, of which lines across it have a part each.
    usdcc_npr::Frame frame = front(true);
    const auto slit = mapOf(512, [](const GfVec2d& p) { return std::abs(p[0] - 0.53) < 0.002 ? 1.0 : 0.0; });
    int found = 0;
    for (const usdcc_npr::Segment& segment : of(linesOf({kGrid, card("Card", -1, slit)}, frame), 0))
        found += levelOf(segment) == 8 ? 1 : 0;
    check(method != "clip" || found >= 15, "is seen all the same: " + std::to_string(found));
}

void testCards()
{
    const usdcc_npr::Frame frame = front(false);
    const GfMatrix4d none(1.0);
    const auto disc = [](const GfVec2d& center, double radius) {
        return [=](const GfVec2d& p) { return (p - center).GetLength() < radius ? 1.0 : 0.0; };
    };
    std::printf("-- a round hole\n");
    const auto first = disc(GfVec2d(0.4, 0.5), 0.3), second = disc(GfVec2d(0.6, 0.55), 0.25);
    const auto lookThrough = [](const std::function<double(const GfVec2d&)>& hole) {
        return [=](const GfVec2d& p) { return !isIn(p, 0.0, 1.0) ? 0 : hole(p) > 0.5 ? 8 : kHidden; };
    };
    const std::vector<usdcc_npr::Segment> one = linesOf({kGrid, card("A", -1, mapOf(512, first))}, frame);
    checkLevels("shows what is behind it", of(one, 0), asOn(frame, -1, none, lookThrough(first)), 1000);
    std::printf("-- two cards\n");
    const std::vector<usdcc_npr::Segment> both =
        linesOf({kGrid, card("A", -1, mapOf(512, first)), card("B", -1.5, mapOf(512, second))}, frame);
    checkLevels("only where both have a hole", of(both, 0), [&](const GfVec2d& pixel) {
        const int a = asOn(frame, -1, none, lookThrough(first))(pixel);
        const int b = asOn(frame, -1.5, none, lookThrough(second))(pixel);
        return a == kAny || b == kAny ? kAny : a == kHidden || b == kHidden ? kHidden : std::max(a, b);
    }, 1000);

    std::printf("-- more or less clear\n");
    const auto ramp = mapOf(256, [](const GfVec2d& p) { return p[0]; }, std::nullopt,
                            {{Map::Wrap::kClamp, Map::Wrap::kClamp}, 0.0, GfMatrix3d(1.0)});
    const auto levelOn = [](const GfVec2d& p) {
        const int level = int(std::floor(p[0] * 8.0 + 0.5));
        return !isIn(p, 0.0, 1.0) ? 0 : level == 0 ? kHidden : level;
    };
    const std::vector<usdcc_npr::Segment> graded = linesOf({kGrid, card("Ramp", -1, ramp)}, frame);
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
    const std::vector<usdcc_npr::Segment> distant =
        linesOf({kGrid, card("Noise", -1, noise)}, frameFrom(GfVec3d(0, -12, 1), GfVec3d(0, 0, 1), true));
    const std::vector<usdcc_npr::Segment> clean =
        linesOf({kGrid, card("Clean", -1, mapOf(2048, first))}, frameFrom(GfVec3d(0, -12, 1), GfVec3d(0, 0, 1), true));
    check(of(distant, 0).size() < 3 * of(clean, 0).size(), "is no noise: " + std::to_string(of(distant, 0).size()) + " parts, " +
                                                           std::to_string(of(clean, 0).size()) + " without any");

    std::printf("-- in a mirror\n");
    usdcc_npr::Frame behind = frameFrom(GfVec3d(0, -6, 1), GfVec3d(0, 0, 1), true);
    behind.settings.styles.reflection.show = true;
    Object mirror = object("Mirror", sheet(-1.5, 1.5, -0.5, 2.5, 2));
    mirror.isMirror = true;
    // The grid faces the mirror, and the card is between the two.
    const GfMatrix4d toFront = GfMatrix4d().SetTranslate(GfVec3d(0, -20, 0));
    Object grid = kGrid;
    grid.transform = toFront;
    usdcc_npr::Frame inside = behind;
    inside.projection = [] {
        GfFrustum frustum;
        frustum.SetOrthographic(-3, 3, -3, 3, 0.1, 40);
        return frustum.ComputeProjectionMatrix();
    }();
    const auto reflected = [&](const std::shared_ptr<const Map>& map) {
        std::vector<usdcc_npr::Segment> found;
        for (const usdcc_npr::Segment& segment : of(linesOf({grid, mirror, card("Card", -10, map)}, inside), 0))
            if (segment.mirror[0] >= 0)
                found.push_back(segment);
        return found;
    };
    const auto lengthOf = [](const std::vector<usdcc_npr::Segment>& segments) {
        double sum = 0.0;
        for (const usdcc_npr::Segment& segment : segments)
            sum += double((segment.p[1] - segment.p[0]).GetLength());
        return sum;
    };
    const double open = lengthOf(reflected(mapOf(4, [](const GfVec2d&) { return 1.0; })));
    const double closed = lengthOf(reflected(nullptr)), hole = lengthOf(reflected(mapOf(512, first)));
    check(open > 1000.0 && closed < 0.1 * open && hole > 0.2 * open && hole < 0.4 * open,
          "a hole shows what is behind it there too: " + text(hole) + " of " + text(open) + ", and " + text(closed) +
              " without");
    const auto ownOf = [&](const std::shared_ptr<const Map>& map) {
        std::vector<usdcc_npr::Segment> found;
        for (const usdcc_npr::Segment& segment : of(linesOf({grid, mirror, card("Card", -10, map)}, inside), 2))
            if (segment.mirror[0] >= 0)
                found.push_back(segment);
        return lengthOf(found);
    };
    // Three units long each side, and a circle of 0.9 around the hole.
    const double around = ownOf(mapOf(512, [](const GfVec2d& p) {
                              return std::clamp((0.3 - (p - GfVec2d(0.4, 0.5)).GetLength()) * 512 + 0.5, 0.0, 1.0);
                          })) / ownOf(nullptr);
    check(std::abs(around - (12.0 + 2.0 * M_PI * 0.9) / 12.0) < 0.01, "and has its border: " + text(around));
}

// The strokes of one object, and how many of them go round.
std::pair<size_t, size_t> strokesOf(const std::vector<usdcc_npr::Segment>& segments)
{
    usdcc_npr::StyleTable styles(usdcc_npr::StyleSettings(), [](const SdfPath&) { return nullptr; });
    const int base = styles.add({});
    std::vector<usdcc_npr::Segment> all = segments;
    for (usdcc_npr::Segment& segment : all)
        segment.style = base + usdcc_npr::StyleTable::index(usdcc_npr::kLineBorder, false);
    usdcc_npr::Strokes strokes;
    usdcc_npr::joinSegments(all, styles, &strokes);
    size_t closed = 0;
    for (const usdcc_npr::Stroke& stroke : strokes.strokes)
        closed += stroke.closed ? 1 : 0;
    return {strokes.strokes.size(), closed};
}

double lengthOf(const std::vector<usdcc_npr::Segment>& segments)
{
    double sum = 0.0;
    for (const usdcc_npr::Segment& segment : segments)
        sum += double((segment.p[1] - segment.p[0]).GetLength());
    return sum;
}

void testBorder()
{
    const GfVec2d middle(0.5, 0.5);
    const auto leaf = [&](const GfVec2d& p) { return (p - middle).GetLength() < 0.35 ? 0.0 : 1.0; };
    // How far the lines are from a circle on the card, both ways.
    const auto checkCircle = [&](const std::string& what, const std::vector<usdcc_npr::Segment>& lines,
                                 const usdcc_npr::Frame& frame, const GfMatrix4d& transform, double most) {
        double off = 0.0, gap = 0.0;
        std::vector<usdcc_npr::Segment> circle;
        for (int i = 0; i < 720; ++i)
        {
            usdcc_npr::Segment piece;
            for (int k = 0; k < 2; ++k)
            {
                const double angle = (i + k) * M_PI / 360;
                const GfVec3d p(std::cos(angle) * 1.05, 0.0, 1.0 + std::sin(angle) * 1.05);
                piece.p[k] = GfVec2f(pixelOf(frame, transform.Transform(p)));
            }
            circle.push_back(piece);
            gap = std::max(gap, distanceTo(lines, GfVec2d(piece.p[0])));
        }
        walk(lines, [&](const GfVec2d& p, const usdcc_npr::Segment&) { off = std::max(off, distanceTo(circle, p)); });
        check(!lines.empty() && off < most && gap < most, what + ": off by " + text(off) + ", gaps of " + text(gap));
    };
    for (const int size : {32, 512, 4096})
        for (const double turn : {0.0, 70.0})
        {
            const GfMatrix4d transform = turned(GfVec3d(0, 0, 1), turn, GfVec3d(0, 0, 0));
            const usdcc_npr::Frame frame = front(false);
            // The first one has values as large as many pixels, and is no closer to a circle than they can tell.
            const auto soft = [&](const GfVec2d& p) {
                return std::clamp(((p - middle).GetLength() - 0.35) * size + 0.5, 0.0, 1.0);
            };
            const std::vector<usdcc_npr::Segment> lines =
                linesOf({card("Leaf", 0, mapOf(size, soft), 1, transform)}, frame);
            checkCircle("a leaf of " + std::to_string(size) + (turn > 0.0 ? ", from the side" : ""), lines, frame, transform,
                        size == 32 ? 1.6 : 0.5);
            const auto [strokes, closed] = strokesOf(lines);
            check(strokes == 1 && closed == 1 && lines.size() < 400,
                  "is one line that goes round, of " + std::to_string(lines.size()) + " pieces");
        }

    std::printf("-- on many squares\n");
    const usdcc_npr::Frame frame = front(false);
    const std::vector<usdcc_npr::Segment> patches = linesOf({card("Leaf", 0, mapOf(512, leaf), 8)}, frame);
    checkCircle("the same", patches, frame, GfMatrix4d(1.0), 0.6);
    check(strokesOf(patches) == std::make_pair(size_t(1), size_t(1)), "and still one line");

    std::printf("-- at the border of the card\n");
    // A band from side to side, whose ends are the card's own border.
    const auto band = mapOf(250, [](const GfVec2d& p) { return std::abs(p[1] - 0.5) < 0.2 ? 0.0 : 1.0; });
    const std::vector<usdcc_npr::Segment> strip = linesOf({card("Band", 0, band)}, frame);
    const std::vector<usdcc_npr::Segment> real = linesOf({object("Real", sheet(-1.5, 1.5, 0.4, 1.6, 0))}, frame);
    checkSame("a band is as a sheet", strip, real, 0.3);
    // What is on one side of a repeated texture is no line on the other one.
    const auto half = mapOf(256, [](const GfVec2d& p) { return p[0] < 0.5 ? 0.0 : 1.0; }, Map::Cut(),
                            {{Map::Wrap::kRepeat, Map::Wrap::kRepeat}, 0.0, GfMatrix3d(1.0)});
    checkSame("and half a card as half a sheet", linesOf({card("Half", 0, half)}, frame),
              linesOf({object("Real", sheet(-1.5, 0.0, -0.5, 2.5, 0))}, frame), 0.3);
    // The texture ends within the card.
    Map::Layout small;
    small.wrap[0] = small.wrap[1] = Map::Wrap::kOutside;
    small.outside = 1.0;
    small.transform = GfMatrix3d(2, 0, 0, 0, 2, 0, -0.5, -0.5, 1);
    const std::vector<usdcc_npr::Segment> inner = linesOf(
        {card("Inner", 0,
              mapOf(
                  256, [](const GfVec2d& p) { return p[0] > 0.9 && p[1] > 0.9 ? 1.0 : 0.0; }, Map::Cut(), small))},
        frame);
    check(strokesOf(inner) == std::make_pair(size_t(1), size_t(1)) &&
              std::abs(lengthOf(inner) - lengthOf(linesOf({object("Real", sheet(-0.75, 0.75, 0.25, 1.75, 0))}, frame))) < 3.0,
          "the end of a texture is one too: " + text(lengthOf(inner)));

    std::printf("-- where a square is there and the next one is not\n");
    usdcc_npr::MeshInput checked = sheet(-1.5, 1.5, -0.5, 2.5, 0, 2);
    usdcc_npr::TextureCoordinates st{TfToken("st"), {}, {}};
    for (const GfVec3i& triangle : checked.triangles)
    {
        const GfVec3f center = (checked.points[size_t(triangle[0])] + checked.points[size_t(triangle[1])] +
                                checked.points[size_t(triangle[2])]) / 3.0f;
        const bool isThere = (center[0] < 0.0f) == (center[2] < 1.0f);
        for (int i = 0; i < 3; ++i)
            st.corners.push_back(isThere ? GfVec2f(0.25f, 0.5f) : GfVec2f(0.75f, 0.5f));
    }
    checked.coordinates = {st};
    Object board = object("Board", checked);
    board.map = half;
    checkSame("the squares have lines around them", linesOf({board}, frame),
              linesOf({object("One", sheet(-1.5, 0, -0.5, 1, 0)), object("Two", sheet(0, 1.5, 1, 2.5, 0))}, frame), 0.05);

    std::printf("-- through something else\n");
    usdcc_npr::Frame crossing = frameFrom(GfVec3d(0, -6, 4), GfVec3d(0, 0, 1), true);
    crossing.settings.styles.types[usdcc_npr::kLineIntersection].show = true;
    const Object floor = object("Floor", box(GfVec3d(-3, -1, 0.9), GfVec3d(3, 1, 1.0)));
    const auto meets = [&](const Object& card) {
        double sum = 0.0;
        for (const usdcc_npr::Segment& segment : linesOf({floor, card}, crossing))
            if (usdcc_npr::StyleTable::typeOf(segment.style) == usdcc_npr::kLineIntersection)
                sum += double((segment.p[1] - segment.p[0]).GetLength());
        return sum;
    };
    const double whole = meets(card("Card", 0, nullptr)), part = meets(card("Card", 0, mapOf(512, leaf)));
    // It is cut a little below the top of the circle's middle, or right at it.
    check(whole > 100.0 && std::abs(part / whole - 0.7) < 0.02, "it meets it only where it is there: " + text(part / whole));
    check(meets(card("Card", 0, mapOf(4, [](const GfVec2d&) { return 1.0; }))) == 0.0, "and nowhere if all is cut out");

    std::printf("-- not asked for\n");
    usdcc_npr::Frame off = frame;
    off.settings.styles.through.show = false;
    checkSame("it is a card as before", linesOf({card("Card", 0, mapOf(512, leaf))}, off),
              linesOf({card("Card", 0, nullptr)}, off), 1e-9);
    std::printf("-- glass\n");
    const auto stained = mapOf(64, [](const GfVec2d& p) { return p[0] < 0.5 ? 0.25 : 0.75; }, std::nullopt);
    checkSame("keeps all of its lines and gets none", linesOf({card("Card", 0, stained)}, frame),
              linesOf({card("Card", 0, nullptr)}, frame), 1e-9);
}

// A ball with holes in it: a curved surface, whose outline ends where it is cut out.
void testShell()
{
    const auto shellOf = [](const std::shared_ptr<const Map>& map) {
        constexpr int kAround = 96, kUp = 48;
        usdcc_npr::MeshInput input;
        std::vector<GfVec2f> places;
        for (int j = 0; j <= kUp; ++j)
            for (int i = 0; i <= kAround; ++i)
            {
                const double a = i * 2 * M_PI / kAround, b = (j / double(kUp) - 0.5) * M_PI;
                input.points.push_back(GfVec3f(GfVec3d(std::cos(a) * std::cos(b), std::sin(a) * std::cos(b), 1 + std::sin(b))));
                places.push_back(GfVec2f(float(i) / kAround, float(j) / kUp));
            }
        usdcc_npr::TextureCoordinates st{TfToken("st"), {}, {}};
        for (int j = 0; j < kUp; ++j)
            for (int i = 0; i < kAround; ++i)
            {
                const int a = j * (kAround + 1) + i, b = a + 1, c = b + kAround + 1, d = c - 1;
                for (const GfVec3i& t : {GfVec3i(a, b, c), GfVec3i(a, c, d)})
                {
                    if ((j == 0 && t[1] == b) || (j == kUp - 1 && t[2] == d))
                        continue;  // no area at a pole
                    input.triangles.push_back(t);
                    input.triangleFaces.push_back(j * kAround + i);
                    for (int k = 0; k < 3; ++k)
                        st.corners.push_back(places[size_t(t[k])]);
                }
            }
        input.coordinates = {st};
        Object result = object("Shell", input);
        result.map = map;
        return result;
    };
    usdcc_npr::Frame frame = front(false);
    // The upper half is not there: a bowl, whose rim is a line all around, the far side of it seen from within.
    const auto bowl = shellOf(mapOf(512, [](const GfVec2d& p) { return p[1] > 0.5 ? 1.0 : 0.0; }));
    frame = frameFrom(GfVec3d(0, -6, 3), GfVec3d(0, 0, 1), false);
    const std::vector<usdcc_npr::Segment> lines = linesOf({bowl}, frame);
    double off = 0.0;
    for (int i = 0; i < 360; ++i)
    {
        const double a = i * M_PI / 180;
        off = std::max(off, distanceTo(lines, pixelOf(frame, GfVec3d(std::cos(a), std::sin(a), 1.0))));
    }
    check(off < 1.0, "the rim of a bowl is whole: off by " + text(off));
    // Nothing is above it, and the outline is below only.
    double most = 0.0;
    const usdcc_npr::Segment* highest = nullptr;
    std::vector<usdcc_npr::Segment> rim;
    for (int i = 0; i < 720; ++i)
    {
        usdcc_npr::Segment piece;
        for (int k = 0; k < 2; ++k)
        {
            const double a = (i + k) * M_PI / 360;
            piece.p[k] = GfVec2f(pixelOf(frame, GfVec3d(std::cos(a), std::sin(a), 1.0)));
        }
        rim.push_back(piece);
    }
    const double level = pixelOf(frame, GfVec3d(1, 0, 1))[1];
    for (const usdcc_npr::Segment& segment : lines)
        for (const GfVec2f& p : segment.p)
            if (double(p[1]) > level + 2.0)
                if (const double distance = distanceTo(rim, GfVec2d(p)); distance > most)
                {
                    most = distance;
                    highest = &segment;
                }
    check(most < 1.0, "and there is no line above it: " + text(most) + (highest ? " at " + text(highest->p[0][0]) : ""));
    const auto sidesOf = [&](const std::vector<usdcc_npr::Segment>& all) {
        double sum = 0.0;
        for (const usdcc_npr::Segment& segment : all)
            if (usdcc_npr::StyleTable::typeOf(segment.style) == usdcc_npr::kLineOutline)
                sum += double((segment.p[1] - segment.p[0]).GetLength());
        return sum;
    };
    const double part = sidesOf(lines) / sidesOf(linesOf({shellOf(nullptr)}, frame));
    check(part > 0.45 && part < 0.56, "half of its outline is left: " + text(part));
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

const std::filesystem::path kFolder = std::filesystem::temp_directory_path() / "usdcc_npr_cutout";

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
    writeImage(of + "mask.png", HioFormatUNorm8, [](double u, double v) {
        return std::vector<int>{isHole(u, v) ? 0 : 255};
    });
    // Each of its colors is a mask of its own.
    writeImage(of + "colors.png", HioFormatUNorm8Vec3srgb, [](double u, double v) {
        return std::vector<int>{u < 0.5 ? 0 : 255, v < 0.5 ? 0 : 255, isHole(u, v) ? 255 : 0};
    });
    // In sRGB it is 0.5 where a number is 188, and 0.74 where one takes it as it is.
    writeImage(of + "grey.png", HioFormatUNorm8Vec3srgb, [](double, double) {
        return std::vector<int>{188, 188, 188};
    });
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
        viewport->set("npr:width", VtValue(3.0f));
        viewport->set("npr:through:show", VtValue(true));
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
    });
    // A mesh without the coordinates is all at the place that the reader falls back to.
    const auto other = [](const std::string& fallback) {
        return node("St", "UsdPrimvarReader_float2", "string inputs:varname = \"other\"" + fallback, "float2 outputs:result");
    };
    expect({
        {"some that the mesh has not: all of it in a hole",
         preview(leaf, "a", "", other("\n        float2 inputs:fallback = (0.1, 0.1)")), kAll},
        {"all of it where the texture is", preview(leaf, "a", "", other("\n        float2 inputs:fallback = (0.6, 0.6)")),
         kNone},
        {"at its corner, if nothing says where", preview(file("p_grey.png") + wrap("repeat"), "r", "", other("")), kAll, 0.5},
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
    const auto elsewhere = [&](const std::string& fallback) {
        return node("St", "ND_geompropvalue_vector2", "string inputs:geomprop = \"other\"" + fallback, "float2 outputs:out") +
               node("Image", "ND_image_float", file("m_mask.png") + by, "float outputs:out") + spread;
    };
    expect({
        {"coordinates that the mesh has not: all of it in a hole",
         surface(elsewhere("\n        float2 inputs:default = (0.1, 0.1)"), opacity), kAll},
        {"all of it where the texture is", surface(elsewhere("\n        float2 inputs:default = (0.6, 0.6)"), opacity),
         kNone},
    });
}

// Two surfaces of MaterialX in a mix. `amount` says how much there is of the second one.
std::string mixed(const std::string& nodes, const std::string& first, const std::string& second,
                  const std::string& amount, const std::string& below = "First.out")
{
    return "def Material \"Look\"\n{\n    token outputs:mtlx:surface.connect = </Look/Surface.outputs:out>\n" + nodes +
           node("First", "ND_open_pbr_surface_surfaceshader", first, "token outputs:out") +
           node("Second", "ND_standard_surface_surfaceshader", second, "token outputs:out") +
           node("Surface", "ND_mix_surfaceshader",
                link("token", "bg", below) + link("token", "fg", "Second.out") + amount, "token outputs:out") +
           "}\n";
}

void testMix()
{
    writeImages("x_");
    const std::string reader = node("St", "ND_geompropvalue_vector2", "string inputs:geomprop = \"st\"", "float2 outputs:out");
    const std::string by = link("float2", "texcoord", "St.out");
    // 1 where the card is printed, 0 in the holes of the print.
    const std::string print = reader + node("Image", "ND_image_float", file("x_mask.png") + by, "float outputs:out");
    const std::string byPrint = link("float", "mix", "Image.out");
    const std::string half = "float inputs:transmission_weight = 0.5", all = "float inputs:transmission_weight = 1";
    const std::string colors =
        reader + node("Image", "ND_image_color3", file("x_colors.png", "srgb_texture") + by, "color3f outputs:out") +
        node("Parts", "ND_separate3_color3", link("color3f", "in", "Image.out"),
             "float outputs:outr\n        float outputs:outg");
    expect({
        {"glass with a print", mixed(print, half, "", byPrint), isHole, 0.5},
        {"glass that holds back nothing", mixed(print, all, "", byPrint), isHole},
        {"so much of each", mixed("", half, "", "float inputs:mix = 0.5"), kAll, 0.25},
        {"all of the first", mixed("", half, "", "float inputs:mix = 0"), kAll, 0.5},
        {"all of the second", mixed(print, half, "", "float inputs:mix = 1"), kNone},
        {"without a word it is the first", mixed("", half, "", ""), kAll, 0.5},
        {"both let as much through", mixed(print, half, "float inputs:transmission = 0.5", byPrint), kAll, 0.5},
        {"only the second does", mixed(print, "", "float inputs:transmission = 0.5", byPrint),
         [](double u, double v) { return !isHole(u, v); }, 0.5},
        {"a number by way of a node",
         mixed(node("Image", "ND_constant_float", "float inputs:value = 0.5", "float outputs:out"), half, "", byPrint),
         kAll, 0.25},
        // Half of the card, and half of that: where the first surface is not there at all, the second one is.
        {"a cut-out under a coat", mixed(print, link("float", "geometry_opacity", "Image.out"), "", "float inputs:mix = 0.5"),
         isHole, 0.5},
        {"a texture for the mix and another for a surface",
         mixed(colors, link("float", "transmission_weight", "Parts.outr") + "color3f inputs:transmission_color = (0.5, 0.5, 0.5)",
               "", link("float", "mix", "Parts.outg")),
         [](double u, double v) { return u > 0.5 && v < 0.5; }, 0.5},
        {"a mix in a mix",
         mixed(node("Inner", "ND_mix_surfaceshader",
                    link("token", "bg", "First.out") + link("token", "fg", "Second.out") + "float inputs:mix = 0.5",
                    "token outputs:out"),
               all, "", "float inputs:mix = 0.5", "Inner.out"),
         kAll, 0.25},
        {"a mix that is not known",
         mixed(reader + node("Image", "ND_noise2d_float", by, "float outputs:out"), all, "", byPrint), kNone},
        // Such a one hides, and the other one is as it is.
        {"a surface that is not known",
         mixed(print + node("Inner", "ND_surface_unlit", "", "token outputs:out"), all, "float inputs:transmission = 1",
               byPrint, "Inner.out"),
         [](double u, double v) { return !isHole(u, v); }},
        {"only one surface", mixed(print, all, "float inputs:transmission = 1", byPrint, "Nothing.out"),
         [](double u, double v) { return !isHole(u, v); }},
    });

    std::printf("-- glass is no hole\n");
    // Clear glass with a print is still there: it keeps its lines, and its print has no outline. A cut-out with the
    // same texture ends where its holes are.
    const auto strokes = [&](const std::string& look) { return Picture(sceneWith(look, kCard)).viewport->render().strokes; };
    const int glass = strokes(mixed(print, half, "", byPrint)), clear = strokes(mixed(print, all, "", byPrint));
    const int cut = strokes(mixed(print, "float inputs:geometry_opacity = 0", "", byPrint));
    check(clear == glass, "clear glass has the lines of any other: " + std::to_string(clear) + " and " + std::to_string(glass));
    check(cut > glass, "a cut-out has an outline too: " + std::to_string(cut));
    const std::string not_ = node("Not", "ND_invert_float", link("float", "in", "Image.out"), "float outputs:out");
    const auto one = [&](const std::string& inputs) { return material(print + not_, inputs, true); };
    const int pane = strokes(one(link("float", "transmission", "Not.out"))),
              tinted = strokes(one(link("float", "transmission", "Not.out") + "color3f inputs:transmission_color = (0.5, 0.5, 0.5)"));
    check(pane == tinted, "and so has one surface with a texture: " + std::to_string(pane) + " and " + std::to_string(tinted));

    std::printf("-- parts without coordinates\n");
    // A mesh without the coordinates of the print is all at one place of it: in a hole here, so it is all glass.
    const std::string elsewhere =
        node("St", "ND_geompropvalue_vector2", "string inputs:geomprop = \"st\"\n        float2 inputs:default = (0.1, 0.1)",
             "float2 outputs:out") +
        node("Image", "ND_image_float", file("x_mask.png") + by, "float outputs:out");
    std::string text = sceneWith(mixed(elsewhere, half, "", byPrint), kCard);
    const std::string st = "texCoord2f[] primvars:st";
    text.replace(text.find(st), st.size(), "texCoord2f[] primvars:unused");
    Picture(text).expect("a mesh without them is all glass", kAll, 0.5);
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

// The outline of what is left of a card, in a picture, in a file and by its ids.
void testOutline()
{
    std::filesystem::create_directories(kFolder);
    writeImage("o_disc.png", HioFormatUNorm8Vec4srgb, [](double u, double v) {
        const double inside = 0.35 - GfVec2d(u - 0.5, v - 0.5).GetLength();
        return std::vector<int>{0, 0, 0, int(std::lround(std::clamp(inside * 64 + 0.5, 0.0, 1.0) * 255))};
    });
    Picture picture(sceneWith(preview(file("o_disc.png")), kCard));
    // The card is 160 pixels wide, around the middle of the picture. How strong the lines are at a distance from it.
    const auto strengthAt = [&](const Result& result, double distance, double angle) {
        float most = 0.0f;
        for (const double aside : {-1.0, 0.0, 1.0})
            most = std::max(most, result.color[4 * at(int(100 + std::cos(angle) * (distance + aside)),
                                                      int(100 + std::sin(angle) * (distance + aside))) + 3]);
        return most;
    };
    const auto count = [&](const Result& result, double distance) {
        int found = 0;
        for (int i = 0; i < 90; ++i)
            found += strengthAt(result, distance, i * M_PI / 45) > 0.9f ? 1 : 0;
        return found;
    };
    const auto border = [&](const Result& result) { return result.color[4 * at(20, 60) + 3]; };
    Result result = picture.viewport->render();
    check(count(result, 56.0) == 90, "a line goes around it: " + std::to_string(count(result, 56.0)) + " of 90 places");
    check(border(result) < 0.05f, "and none around the card");
    const int id = result.primId[at(156, 100)];
    check(id >= 0 && result.elementId[at(156, 100)] == 0 && result.primId[at(20, 60)] < 0, "it is the card's");
    picture.viewport->set("npr:pickSurfaces", VtValue(true));
    const Result filled = picture.viewport->render();
    check(filled.primId[at(100, 100)] == id && filled.primId[at(30, 100)] < 0,
          "a click finds the card where it is there, and nothing where it is cut out");
    picture.viewport->set("npr:pickSurfaces", VtValue(false));
    picture.viewport->set("npr:border:color", VtValue(GfVec3f(1.0f, 0.0f, 0.0f)));
    result = picture.viewport->render();
    check(result.color[4 * at(156, 100)] > 0.9f, "it looks as a border does");
    const std::filesystem::path written = kFolder / "outline.svg";
    check(picture.viewport->invoke("writeSvg", {{"file", VtValue(written.string())}}), "a file");
    std::stringstream content;
    content << std::ifstream(written).rdbuf();
    const std::string svg = content.str();
    const size_t group = svg.find("<g id=\"border\""), end = svg.find("</g>", group);
    // The squares have no surface behind them, so their lines are borders too.
    std::string round;
    for (size_t path = svg.find("<path", group); path != std::string::npos && path < end; path = svg.find("<path", path + 1))
        if (const std::string one = svg.substr(path, svg.find("/>", path) - path);
            one.find_first_of("cCsS", one.find(" d=\"") + 4) != std::string::npos)
            round = one;
    check(!round.empty() && round.size() < 6000, "has it as a curve: " + std::to_string(round.size()) + " characters");
    picture.viewport->set("npr:border:show", VtValue(false));
    check(picture.viewport->render().linePixels() == 0, "without borders there is no line at all");
    picture.viewport->set("npr:border:show", VtValue(true));
    picture.viewport->set("npr:through:show", VtValue(false));
    result = picture.viewport->render();
    check(count(result, 56.0) < 30 && border(result) > 0.9f, "without lines behind clear surfaces it is a card again");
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
    // Some that the mesh has not: all of it is where the reader says, in a hole here.
    picture.stage->GetPrimAtPath(SdfPath("/Look/St"))
        .CreateAttribute(TfToken("inputs:fallback"), SdfValueTypeNames->Float2)
        .Set(GfVec2f(0.1f, 0.1f));
    attribute("/Look/St.inputs:varname").Set(std::string("third"));
    picture.expect("coordinates that the mesh has not", kAll);
    UsdGeomPrimvarsAPI(picture.stage->GetPrimAtPath(SdfPath("/Card")))
        .CreatePrimvar(TfToken("third"), SdfValueTypeNames->TexCoord2fArray, UsdGeomTokens->vertex)
        .Set(VtVec2fArray{{0, 0}, {1, 0}, {1, 1}, {0, 1}});
    picture.expect("until it has them", isHole);
    attribute("/Look/Surface.inputs:opacityThreshold").Set(1.5f);
    picture.expect("a threshold above all", kAll);
    attribute("/Look/Surface.inputs:opacityThreshold").Set(0.5f);
    picture.viewport->set("npr:through:show", VtValue(false));
    picture.expect("not asked for", kNone);
    picture.viewport->set("npr:through:show", VtValue(true));
    picture.expect("and again", isHole);
    UsdGeomPrimvarsAPI(picture.stage->GetPrimAtPath(SdfPath("/Card")))
        .CreatePrimvar(TfToken("npr:transmission"), SdfValueTypeNames->Float, UsdGeomTokens->constant)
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
        {"trace", testTrace},     {"border", testBorder},           {"shell", testShell},
        {"map", testMap},         {"coordinates", testCoordinates}, {"hole", testHole},     {"cards", testCards},
        {"preview", testPreview}, {"materialx", testMaterialX},     {"meshes", testMeshes}, {"changes", testChanges},
        {"outline", testOutline}, {"mix", testMix},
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
