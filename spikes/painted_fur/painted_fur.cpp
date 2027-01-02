// Spike: fur as paint. Strokes of a brush that are made up on the skin, as tufts are, but wide, all over the skin, in
// its colors and in its light, and laid so that each lies over the next one's start. See README.md.
#include "groom.h"

#include "core/colorMap.h"
#include "core/renderer.h"
#include "core/scene.h"
#include "core/tufts.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/imaging/hio/image.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

using namespace pxr;
using namespace usdcc_npr;

namespace {

// A wall in the evening, behind the animal.
const GfVec3f kSheet(0.2f, 0.17f, 0.24f);
const auto kGoOn = [] { return false; };
const SdfPath kBrush("/Brush"), kFurBrush("/FurBrush"), kCoat("/Coat"), kDark("/Dark");
const TfToken kSt("st");

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

float smooth(float from, float to, float x)
{
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float fromLinear(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }

// What a file has of a picture: three bytes a pixel, rows from the top.
std::vector<unsigned char> bytesOf(const Image& image)
{
    std::vector<unsigned char> data(size_t(image.width) * size_t(image.height) * 3);
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x)
        {
            const float* in = &image.color[4 * (size_t(image.height - 1 - y) * size_t(image.width) + size_t(x))];
            unsigned char* out = &data[3 * (size_t(y) * size_t(image.width) + size_t(x))];
            for (int c = 0; c < 3; ++c)
            {
                const float onSheet = std::clamp(in[c] + (1.0f - in[3]) * kSheet[c], 0.0f, 1.0f);
                out[c] = (unsigned char)std::lround(255.0f * fromLinear(onSheet));
            }
        }
    return data;
}

bool writePicture(const std::string& path, const Image& image)
{
    std::vector<unsigned char> data = bytesOf(image);
    HioImage::StorageSpec storage;
    storage.width = image.width;
    storage.height = image.height;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = data.data();
    const HioImageSharedPtr file = HioImage::OpenForWriting(path);
    return file && file->Write(storage);
}

// How much two pictures differ: the mean over their pixels, where black against white is 1.
double differenceOf(const Image& a, const Image& b)
{
    const std::vector<unsigned char> one = bytesOf(a), other = bytesOf(b);
    double sum = 0.0;
    for (size_t i = 0; i < one.size(); ++i)
        sum += std::abs(int(one[i]) - int(other[i]));
    return sum / (255.0 * double(one.size()));
}

// Several pictures side by side, with white between them, each `by` times smaller.
Image sheetOf(const std::vector<const Image*>& pictures, int columns, int by = 2)
{
    const int gap = 8, w = pictures[0]->width / by, h = pictures[0]->height / by;
    const int rows = (int(pictures.size()) + columns - 1) / columns;
    Image sheet;
    sheet.reset(columns * w + (columns - 1) * gap, rows * h + (rows - 1) * gap);
    std::fill(sheet.color.begin(), sheet.color.end(), 1.0f);
    for (size_t i = 0; i < pictures.size(); ++i)
    {
        const Image& image = *pictures[i];
        const int left = int(i) % columns * (w + gap), bottom = (rows - 1 - int(i) / columns) * (h + gap);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                float* out = &sheet.color[4 * (size_t(bottom + y) * size_t(sheet.width) + size_t(left + x))];
                for (int c = 0; c < 3; ++c)
                {
                    float sum = 0.0f;
                    for (int part = 0; part < by * by; ++part)
                    {
                        const size_t from = size_t(by * y + part / by) * size_t(image.width) + size_t(by * x + part % by);
                        const float* in = &image.color[4 * from];
                        sum += in[c] + (1.0f - in[3]) * kSheet[c];
                    }
                    out[c] = sum / float(by * by);
                }
            }
    }
    return sheet;
}

// The coat of the animal, as one sees it from its side: a map of its colors, and where a place of the animal is on it.
constexpr int kMapSize = 512;
const GfVec2f kMapLow(-2.5f, -1.0f), kMapSize2(4.6f, 2.7f);

GfVec2f onMap(const GfVec3f& p)
{
    return GfVec2f((p[0] - kMapLow[0]) / kMapSize2[0], (p[1] - kMapLow[1]) / kMapSize2[1]);
}

// A back in grey and brown, a light belly and face, a dark mask around the eyes, dark ears, and rings on the tail.
GfVec3f coatAt(float x, float y)
{
    const GfVec3f grey(0.2f, 0.185f, 0.18f), brown(0.26f, 0.19f, 0.13f), cream(0.78f, 0.7f, 0.56f), dark(0.035f, 0.03f, 0.035f);
    // The tail, by how far along it a place is.
    const GfVec2f tail[3] = {{-0.85f, 0.05f}, {-1.55f, 0.0f}, {-1.8f, 0.95f}};
    float along = 0.0f, least = 1e30f;
    for (int i = 0; i <= 64; ++i)
    {
        const float s = float(i) / 64.0f;
        const GfVec2f at = tail[0] * (1 - s) * (1 - s) + tail[1] * 2 * s * (1 - s) + tail[2] * s * s;
        if (const float d = (at - GfVec2f(x, y)).GetLengthSq(); d < least)
            least = d, along = s;
    }
    if (x < -0.98f && (along > 0.02f || x < -1.1f))
        return std::fmod(along * 5.5f + 0.25f, 1.0f) < 0.45f ? dark : GfLerp(0.5f, grey, cream);
    // The head.
    if (x > 0.62f && y > -0.1f)
    {
        const float mask = std::hypot((x - 1.36f) / 0.3f, (y - 0.63f) / 0.13f);
        if (mask < 1.0f)
            return dark;
        if (y > 1.02f)
            return y > 1.16f ? dark : grey;
        if (mask < 1.45f || x > 1.38f || y < 0.42f)
            return cream;
        return GfLerp(smooth(0.6f, 0.9f, y), grey, brown);
    }
    // The body: the belly has a wavy border.
    const float border = -0.16f + 0.07f * std::sin(5.0f * x) + 0.1f * smooth(0.3f, 0.9f, x);
    if (y < border)
        return cream;
    return GfLerp(smooth(0.1f, 0.6f, y), grey, brown);
}

std::shared_ptr<const ColorMap> makeCoat()
{
    std::vector<GfVec3f> values;
    values.reserve(size_t(kMapSize) * kMapSize);
    for (int y = 0; y < kMapSize; ++y)
        for (int x = 0; x < kMapSize; ++x)
            values.push_back(coatAt(kMapLow[0] + (float(x) + 0.5f) / kMapSize * kMapSize2[0],
                                    kMapLow[1] + (float(y) + 0.5f) / kMapSize * kMapSize2[1]));
    return std::make_shared<const ColorMap>(kMapSize, kMapSize, std::move(values), ClearMap::Layout(), GfVec3f(0.0f));
}

// What is drawn of the animal.
struct Look
{
    bool hasFur = true;   // painted fur
    bool hasSkin = true;  // paint on the skin below
    float longer = 1.0f;  // how many times as long the fur is
    // The fur is at most this long. That of the tail is made for lines, and longer than the tail is thick: as paint
    // it is a few feathers.
    float longest = 0.24f;
    float lift = -1.0f;   // if not less than 0, in place of what the skins say
    float bristles = 0.12f;
    float relief = 0.0f;  // how high the paint of the fur stands
    // What npr:fur:cover, npr:fur:width and npr:fur:widest say. The fur of the tail is long, and the tail is thin.
    float cover = kUsualFurCover, wide = kUsualFurWidth, widest = 0.09f;
    // And npr:fur:variety, npr:fur:shade, npr:fur:shade:soft and npr:fur:overlap.
    float variety = kUsualFurVariety, shade = kUsualFurShade, soft = kUsualFurSoft, overlap = kUsualFurOverlap;
};

void build(const Groom& groom, const Look& look, Scene* scene, GfRange3d* bounds)
{
    // Flat paint that covers, as gouache. A brush that runs out would do so on every piece of a stroke.
    StyleEdits brush;
    brush.show = true;
    brush.medium = Medium::kOil;
    brush.width = 10.0f;  // the bristles of a brush are as fine as this says. The strokes have their own widths
    brush.load = 1.6f;
    brush.bristles = look.bristles;
    brush.relief = brush.gloss = brush.runOut = brush.mix = 0.0f;
    scene->setStyle(kBrush, brush);
    StyleEdits furBrush = brush;
    furBrush.relief = look.relief;
    scene->setStyle(kFurBrush, furBrush);

    ColorMaterial coat;
    coat.key = "coat";
    coat.load = [] { return std::optional<GfVec3f>(GfVec3f(0.3f, 0.27f, 0.23f)); };
    coat.loadMap = [] { return makeCoat(); };
    coat.coordinates = kSt;
    scene->setColorMaterial(kCoat, coat);
    ColorMaterial dark;
    dark.key = "dark";
    dark.color = GfVec3f(0.02f, 0.018f, 0.02f);
    scene->setColorMaterial(kDark, dark);

    for (size_t s = 0; s < groom.skins.size(); ++s)
    {
        const Skin& skin = groom.skins[s];
        MeshInput input;
        input.points.assign(skin.points.begin(), skin.points.end());
        input.triangles.assign(skin.triangles.begin(), skin.triangles.end());
        for (size_t t = 0; t < skin.triangles.size(); ++t)
            input.triangleFaces.push_back(int(t));
        input.smooth = true;
        input.normals = skin.normals;
        TextureCoordinates coordinates;
        coordinates.name = kSt;
        for (const GfVec3i& triangle : skin.triangles)
            for (int k = 0; k < 3; ++k)
                coordinates.corners.push_back(onMap(skin.points[size_t(triangle[k])]));
        input.coordinates = {coordinates};
        if (skin.hasFur())
        {
            input.fur.directions.assign(skin.direction.begin(), skin.direction.end());
            const float lift = look.lift >= 0.0f ? look.lift : skin.lift;
            for (const float length : skin.length)
                input.fur.shapes.push_back(GfVec3f(std::min(length * look.longer, look.longest), lift, 0.0f));
            input.fur.hasLength = input.fur.hasLift = true;
        }
        const auto mesh = std::make_shared<Mesh>();
        mesh->build(input);
        Placement placement;
        placement.instances = {GfMatrix4d(1.0)};
        placement.styles = {{}};
        StyleBinding& binding = placement.styles[0];
        if (look.hasSkin || !skin.hasFur())
        {
            binding.marks.marks = SurfaceMarks::kPaint;
            binding.marks.spacing = 9.0f;
            binding.marks.detail = 0.4f;
            binding.marks.style = kBrush;
        }
        if (look.hasFur && skin.hasFur())
        {
            binding.fur.fur = SurfaceFur::kPaint;
            binding.fur.style = kFurBrush;
            binding.fur.cover = look.cover;
            binding.fur.width = look.wide;
            binding.fur.widest = look.widest;
            binding.fur.variety = look.variety;
            binding.fur.shade = look.shade;
            binding.fur.soft = look.soft;
            binding.fur.overlap = look.overlap;
        }
        placement.instanceStyles = {0};
        placement.primId = int(s);
        placement.mirror.material = skin.hasFur() ? kCoat : kDark;
        scene->setMesh(SdfPath("/" + skin.name), mesh, placement);
        for (const GfVec3f& p : skin.points)
            bounds->UnionWith(GfVec3d(p));
    }
    scene->applyEdits();
}

// From the front, a little from the side and from above, `turn` degrees further around the animal, and `away` times
// as far as it takes to see all of it. It looks at `part` of the way from the middle to the head.
Frame frameOf(const GfRange3d& bounds, int width, int height, double turn, double away, double part)
{
    const GfVec3d middle = bounds.GetMidpoint() + (GfVec3d(1.1, 0.5, 0.0) - bounds.GetMidpoint()) * part;
    const double angle = GfDegreesToRadians(28.0 + turn), reach = 0.5 * bounds.GetSize().GetLength();
    const GfVec3d from = GfVec3d(std::sin(angle), 0.3, std::cos(angle)).GetNormalized();
    constexpr double kAngle = 30.0;
    Frame frame;
    const double distance = away * 1.02 * reach / std::tan(GfDegreesToRadians(0.5 * kAngle));
    frame.view.SetLookAt(middle + from * distance, middle, GfVec3d(0, 1, 0));
    GfFrustum frustum;
    frustum.SetPerspective(kAngle, false, double(width) / double(height), 0.1, 100.0);
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.width = width;
    frame.height = height;
    frame.window = GfRect2i(GfVec2i(0), width, height);
    Settings& settings = frame.settings;
    settings.styles.referenceHeight = 0.0f;  // lengths are pixels of this picture
    settings.styles.paper.show = true;
    settings.styles.paper.color = kSheet;
    settings.styles.line.show = false;
    settings.pickSurfaces = false;
    // From the upper left of the first picture, and a little from the front: it stays where it is while the camera turns.
    const GfVec3d first = GfVec3d(std::sin(GfDegreesToRadians(28.0)), 0.3, std::cos(GfDegreesToRadians(28.0))).GetNormalized();
    GfMatrix4d look;
    look.SetLookAt(first, GfVec3d(0.0), GfVec3d(0, 1, 0));
    settings.markLight = look.GetInverse().TransformDir(GfVec3d(-0.55, 0.65, 0.5)).GetNormalized();
    return frame;
}

struct Drawn
{
    Image image;
    RenderStats stats;
    double seconds = 0.0;
};

Drawn draw(const Groom& groom, const Look& look, int width, int height, double turn = 0.0, double away = 1.0,
           double part = 0.0, int times = 1)
{
    Scene scene;
    GfRange3d bounds;
    build(groom, look, &scene, &bounds);
    const Frame frame = frameOf(bounds, width, height, turn, away, part);
    Drawn drawn;
    // Once before, so that the time is that of a picture and not that of the map. Then the fastest of a few: the
    // machine may be busy with something else.
    render(scene, frame, kGoOn, &drawn.image, &drawn.stats);
    drawn.seconds = 1e30;
    for (int i = 0; i < times; ++i)
    {
        const double start = now();
        render(scene, frame, kGoOn, &drawn.image, &drawn.stats);
        drawn.seconds = std::min(drawn.seconds, now() - start);
    }
    return drawn;
}

// The strokes of the fur alone: which there are, by their own numbers, with how long each is in pixels.
struct Fur
{
    std::map<uint32_t, float> lengths;
    size_t pieces = 0;
    double seconds = 0.0;
};

Fur furOf(const Groom& groom, const Look& look, int width, int height, double turn, double away = 1.0)
{
    Scene scene;
    GfRange3d bounds;
    build(groom, look, &scene, &bounds);
    Frame frame = frameOf(bounds, width, height, turn, away, 0.0);
    frame.settings.styles.line.show = true;
    scene.commit(frame, kGoOn);
    StyleTable styles(frame.settings.styles, [](const SdfPath&) { return nullptr; }, double(frame.height));
    Strokes strokes;
    TuftStats stats;
    Fur fur;
    fur.seconds = 1e30;
    for (int i = 0; i < 7; ++i)
    {
        strokes = {};
        stats = {};
        const double start = now();
        addTufts(scene, frame, kGoOn, &styles, &strokes, &stats);
        fur.seconds = std::min(fur.seconds, now() - start);
    }
    fur.pieces = strokes.strokes.size();
    for (const Stroke& stroke : strokes.strokes)
        fur.lengths[stroke.brush] += strokes.points[stroke.end - 1].distance - strokes.points[stroke.begin].distance;
    return fur;
}

// The animal as a stage that asks for painted fur, as a host would have it: `npr:fur = "paint"` on its root, what its
// points say about the fur as primvars, and its coat as a texture of its material, in a file beside the stage.
bool writeStage(const std::string& path, const Groom& groom, const Look& look, int width, int height)
{
    const UsdStageRefPtr stage = UsdStage::CreateNew(path);
    if (!stage)
        return false;
    UsdGeomSetStageUpAxis(stage, UsdGeomTokens->y);
    const UsdPrim animal = UsdGeomXform::Define(stage, SdfPath("/Animal")).GetPrim();
    stage->SetDefaultPrim(animal);
    const auto say = [](const UsdPrim& prim, const char* name, const SdfValueTypeName& type, const VtValue& value) {
        prim.CreateAttribute(TfToken(name), type, true).Set(value);
    };
    const auto input = [](UsdShadeShader& shader, const char* name, const SdfValueTypeName& type, const VtValue& value) {
        shader.CreateInput(TfToken(name), type).Set(value);
    };

    // The same flat paint for the skin as the fur has by itself.
    const UsdPrim brush = stage->DefinePrim(SdfPath("/Animal/Brush"), TfToken("LineStyle"));
    say(brush, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("oil")));
    say(brush, "npr:load", SdfValueTypeNames->Float, VtValue(1.6f));
    say(brush, "npr:bristles", SdfValueTypeNames->Float, VtValue(look.bristles));
    for (const char* const flat : {"npr:relief", "npr:gloss", "npr:runOut", "npr:mix"})
        say(brush, flat, SdfValueTypeNames->Float, VtValue(0.0f));
    say(animal, "npr:marks", SdfValueTypeNames->Token, VtValue(TfToken("paint")));
    say(animal, "npr:marks:spacing", SdfValueTypeNames->Float, VtValue(9.0f));
    say(animal, "npr:marks:detail", SdfValueTypeNames->Float, VtValue(0.4f));
    animal.CreateRelationship(TfToken("npr:marks:style"), true).SetTargets({brush.GetPath()});
    say(animal, "npr:fur", SdfValueTypeNames->Token, VtValue(TfToken("paint")));
    say(animal, "npr:fur:cover", SdfValueTypeNames->Float, VtValue(look.cover));
    say(animal, "npr:fur:width", SdfValueTypeNames->Float, VtValue(look.wide));
    say(animal, "npr:fur:widest", SdfValueTypeNames->Float, VtValue(look.widest));
    say(animal, "npr:fur:variety", SdfValueTypeNames->Float, VtValue(look.variety));
    say(animal, "npr:fur:shade", SdfValueTypeNames->Float, VtValue(look.shade));
    say(animal, "npr:fur:shade:soft", SdfValueTypeNames->Float, VtValue(look.soft));
    say(animal, "npr:fur:overlap", SdfValueTypeNames->Float, VtValue(look.overlap));

    // The coat as a picture, rows from the top.
    const std::string folder = path.substr(0, path.find_last_of('/') + 1);
    std::vector<unsigned char> bytes;
    for (int y = kMapSize - 1; y >= 0; --y)
        for (int x = 0; x < kMapSize; ++x)
        {
            const GfVec3f color = coatAt(kMapLow[0] + (float(x) + 0.5f) / kMapSize * kMapSize2[0],
                                         kMapLow[1] + (float(y) + 0.5f) / kMapSize * kMapSize2[1]);
            for (int c = 0; c < 3; ++c)
                bytes.push_back((unsigned char)std::lround(255.0f * fromLinear(color[c])));
        }
    HioImage::StorageSpec storage;
    storage.width = storage.height = kMapSize;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = bytes.data();
    const HioImageSharedPtr file = HioImage::OpenForWriting(folder + "coat.png");
    if (!file || !file->Write(storage))
        return false;

    UsdGeomScope::Define(stage, SdfPath("/Animal/Looks"));
    const auto material = [&](const char* name, const GfVec3f& color, bool hasCoat) {
        const std::string at = std::string("/Animal/Looks/") + name;
        UsdShadeMaterial made = UsdShadeMaterial::Define(stage, SdfPath(at));
        UsdShadeShader surface = UsdShadeShader::Define(stage, SdfPath(at + "/Surface"));
        surface.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
        input(surface, "roughness", SdfValueTypeNames->Float, VtValue(1.0f));
        made.CreateSurfaceOutput().ConnectToSource(surface.ConnectableAPI(), TfToken("surface"));
        if (!hasCoat)
        {
            input(surface, "diffuseColor", SdfValueTypeNames->Color3f, VtValue(color));
            return made;
        }
        UsdShadeShader reader = UsdShadeShader::Define(stage, SdfPath(at + "/Coordinates"));
        reader.CreateIdAttr(VtValue(TfToken("UsdPrimvarReader_float2")));
        input(reader, "varname", SdfValueTypeNames->String, VtValue(std::string("st")));
        UsdShadeShader texture = UsdShadeShader::Define(stage, SdfPath(at + "/Texture"));
        texture.CreateIdAttr(VtValue(TfToken("UsdUVTexture")));
        input(texture, "file", SdfValueTypeNames->Asset, VtValue(SdfAssetPath("./coat.png")));
        input(texture, "sourceColorSpace", SdfValueTypeNames->Token, VtValue(TfToken("sRGB")));
        texture.CreateInput(TfToken("st"), SdfValueTypeNames->Float2)
            .ConnectToSource(reader.ConnectableAPI(), TfToken("result"));
        surface.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f)
            .ConnectToSource(texture.ConnectableAPI(), TfToken("rgb"));
        return made;
    };
    const UsdShadeMaterial coat = material("Coat", GfVec3f(0.3f, 0.27f, 0.23f), true);
    const UsdShadeMaterial dark = material("Dark", GfVec3f(0.02f, 0.018f, 0.02f), false);

    GfRange3d bounds;
    for (const Skin& skin : groom.skins)
    {
        UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath("/Animal/" + skin.name));
        VtIntArray counts(skin.triangles.size(), 3), indices;
        for (const GfVec3i& t : skin.triangles)
            indices.insert(indices.end(), {t[0], t[1], t[2]});
        mesh.CreatePointsAttr(VtValue(VtVec3fArray(skin.points.begin(), skin.points.end())));
        mesh.CreateFaceVertexCountsAttr(VtValue(counts));
        mesh.CreateFaceVertexIndicesAttr(VtValue(indices));
        mesh.CreateNormalsAttr(VtValue(VtVec3fArray(skin.normals.begin(), skin.normals.end())));
        mesh.SetNormalsInterpolation(UsdGeomTokens->vertex);
        mesh.CreateSubdivisionSchemeAttr(VtValue(UsdGeomTokens->none));
        VtVec2fArray st;
        for (const GfVec3f& p : skin.points)
        {
            st.push_back(onMap(p));
            bounds.UnionWith(GfVec3d(p));
        }
        const UsdGeomPrimvarsAPI primvars(mesh);
        primvars.CreatePrimvar(kSt, SdfValueTypeNames->TexCoord2fArray, UsdGeomTokens->vertex).Set(st);
        UsdShadeMaterialBindingAPI::Apply(mesh.GetPrim()).Bind(skin.hasFur() ? coat : dark);
        if (!skin.hasFur())
        {
            say(mesh.GetPrim(), "npr:fur", SdfValueTypeNames->Token, VtValue(TfToken("none")));
            continue;
        }
        VtFloatArray lengths;
        for (const float length : skin.length)
            lengths.push_back(std::min(length * look.longer, look.longest));
        primvars.CreatePrimvar(TfToken("npr:fur:direction"), SdfValueTypeNames->Vector3fArray, UsdGeomTokens->vertex)
            .Set(VtVec3fArray(skin.direction.begin(), skin.direction.end()));
        primvars.CreatePrimvar(TfToken("npr:fur:length"), SdfValueTypeNames->FloatArray, UsdGeomTokens->vertex).Set(lengths);
        primvars.CreatePrimvar(TfToken("npr:fur:lift"), SdfValueTypeNames->Float, UsdGeomTokens->constant)
            .Set(look.lift >= 0.0f ? look.lift : skin.lift);
    }

    // The camera of the first picture.
    const Frame frame = frameOf(bounds, width, height, 0.0, 1.0, 0.0);
    UsdGeomCamera camera = UsdGeomCamera::Define(stage, SdfPath("/Camera"));
    camera.AddTransformOp().Set(frame.view.GetInverse());
    // 30 degrees from side to side, as frameOf() has it.
    const float wide = 36.0f;
    camera.CreateHorizontalApertureAttr(VtValue(wide));
    camera.CreateVerticalApertureAttr(VtValue(wide * float(height) / float(width)));
    camera.CreateFocalLengthAttr(VtValue(float(0.5 * wide / std::tan(GfDegreesToRadians(15.0)))));
    camera.CreateClippingRangeAttr(VtValue(GfVec2f(0.1f, 100.0f)));
    return stage->GetRootLayer()->Save();
}

}  // namespace

int main(int argc, char** argv)
{
    std::string out = ".", stage;
    int width = 1200, height = 900;
    Look look;
    for (int i = 1; i < argc; ++i)
    {
        const auto number = [&] { return i + 1 < argc ? std::atof(argv[++i]) : 0.0; };
        if (!std::strcmp(argv[i], "--width"))
            width = int(number());
        else if (!std::strcmp(argv[i], "--height"))
            height = int(number());
        else if (!std::strcmp(argv[i], "--cover"))
            look.cover = float(number());
        else if (!std::strcmp(argv[i], "--wide"))
            look.wide = float(number());
        else if (!std::strcmp(argv[i], "--widest"))
            look.widest = float(number());
        else if (!std::strcmp(argv[i], "--variety"))
            look.variety = float(number());
        else if (!std::strcmp(argv[i], "--shade"))
            look.shade = float(number());
        else if (!std::strcmp(argv[i], "--soft"))
            look.soft = float(number());
        else if (!std::strcmp(argv[i], "--overlap"))
            look.overlap = float(number());
        else if (!std::strcmp(argv[i], "--stage"))
            stage = i + 1 < argc ? argv[++i] : "";
        else if (!std::strcmp(argv[i], "--relief"))
            look.relief = float(number());
        else if (!std::strcmp(argv[i], "--longer"))
            look.longer = float(number());
        else if (!std::strcmp(argv[i], "--longest"))
            look.longest = float(number());
        else if (!std::strcmp(argv[i], "--lift"))
            look.lift = float(number());
        else if (!std::strcmp(argv[i], "--bristles"))
            look.bristles = float(number());
        else
            out = argv[i];
    }
    const Groom groom = makeAnimal(100, 1);
    if (!stage.empty())
    {
        const bool isWritten = writeStage(stage, groom, look, width, height);
        std::printf("%s %s\n", isWritten ? "wrote" : "could not write", stage.c_str());
        return isWritten ? 0 : 1;
    }

    std::map<std::string, Drawn> pictures;
    const auto add = [&](const char* name, const Look& with, double turn = 0.0, double away = 1.0, double part = 0.0) {
        Drawn drawn = draw(groom, with, width, height, turn, away, part, 7);
        writePicture(out + "/" + name + ".png", drawn.image);
        std::printf("%-8s %6zu strokes on the skin, %6zu places of fur, %6zu strokes of them seen, %.2f s\n", name,
                    drawn.stats.surfaceMarks, drawn.stats.tufts.tufts, drawn.stats.tufts.strokes, drawn.seconds);
        return &pictures.emplace(name, std::move(drawn)).first->second;
    };

    // The skin alone, then the fur on it.
    Look bare = look;
    bare.hasFur = false;
    add("skin", bare);
    add("fur", look);
    // The fur without the skin below, which shows what it covers.
    Look alone = look;
    alone.hasSkin = false;
    add("alone", alone);
    // Closer, and farther away.
    add("near", look, 0.0, 0.42, 0.8);
    add("far", look, 0.0, 2.5);
    // From behind.
    add("behind", look, 150.0);
    const Image sheet = sheetOf({&pictures["skin"].image, &pictures["fur"].image, &pictures["alone"].image,
                                 &pictures["near"].image, &pictures["far"].image, &pictures["behind"].image}, 3);
    writePicture(out + "/sheet.png", sheet);
    // For the README of the renderer.
    writePicture(out + "/doc.png", sheetOf({&pictures["skin"].image, &pictures["fur"].image, &pictures["near"].image}, 3));

    // What stays while the camera turns: the strokes, and the picture.
    for (const double turn : {0.25, 2.0})
    {
        const Fur first = furOf(groom, look, width, height, 0.0), then = furOf(groom, look, width, height, turn);
        size_t same = 0;
        double all = 0.0, gone = 0.0;
        for (const auto& [key, length] : first.lengths)
        {
            all += double(length);
            if (then.lengths.count(key))
                ++same;
            else
                gone += double(length);
        }
        const size_t left = first.lengths.size() - same;
        std::printf("turned by %.2f degrees: %zu of %zu strokes stay (%.1f %%), in %zu pieces, found in %.3f s.", turn, same,
                    first.lengths.size(), 100.0 * double(same) / double(first.lengths.size()), first.pieces, first.seconds);
        std::printf(" Those that go are %.0f %% as long as the mean\n",
                    left ? 100.0 * (gone / double(left)) / (all / double(first.lengths.size())) : 0.0);
        // How much the picture of that name changes with the camera turned, with what is set now.
        const auto change = [&](const char* name, const Look& with) {
            return differenceOf(pictures[name].image, draw(groom, with, width, height, turn).image);
        };
        std::printf("    the picture changes by %.4f with the skin alone, and by %.4f with fur\n", change("skin", bare),
                    change("fur", look));
    }
    return 0;
}
