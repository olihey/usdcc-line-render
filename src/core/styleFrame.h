// Full-frame stylization types, G-buffer transport, and final line compositing.
#pragma once

#include "core/frame.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace usdcc_npr {

// Which full-frame style each object has: 0 is that of the frame, and the others are counted by whoever draws them.
struct ObjectStyles
{
    std::vector<int> ofPrim;  // by primId
    // By primId, for one whose instances differ: by instanceId.
    std::map<int32_t, std::vector<int>> ofInstance;

    bool empty() const { return ofPrim.empty() && ofInstance.empty(); }
    int find(int32_t primId, int32_t instanceId) const
    {
        if (primId < 0)
            return 0;
        if (!ofInstance.empty())
            if (const auto found = ofInstance.find(primId); found != ofInstance.end())
                return instanceId >= 0 && size_t(instanceId) < found->second.size() ? found->second[size_t(instanceId)]
                                                                                    : 0;
        return size_t(primId) < ofPrim.size() ? ofPrim[size_t(primId)] : 0;
    }
};

// All channels share the same width x height layout (rows from bottom, matching Hydra buffers).
// Optional channels may be empty when not produced or not required by a backend.
struct StyleBuffers
{
    int width = 0;
    int height = 0;

    // From the base renderer (hdUcr):
    std::vector<float> color;            // 4 floats/pixel, linear RGBA (premultiplied)
    std::vector<float> albedo;           // 3 floats/pixel, linear RGB
    std::vector<float> normal;           // 3 floats/pixel, camera-space normal (Neye)
    std::vector<float> depth;            // 1 float/pixel, Hydra NDC depth [0, 1]
    std::vector<float> directDiffuse;    // 3 floats/pixel, lpe:C<RD>L
    std::vector<float> indirectDiffuse;  // 3 floats/pixel, lpe:C<RD>.+L
    std::vector<float> specular;         // 3 floats/pixel, lpe:C<RS>.*L
    std::vector<int32_t> primId;         // 1 int/pixel, -1 for background
    std::vector<int32_t> instanceId;     // 1 int/pixel, -1 for no instance. Empty if none has a style of its own
    std::vector<int32_t> volumeIds;      // the primIds that are volumes, sorted
    ObjectStyles objectStyles;           // nothing if all have that of the frame

    // From usdcc_npr_core (lines):
    std::vector<float> linesColor;       // 4 floats/pixel, premultiplied linear RGBA
    std::vector<float> linesDepth;       // 1 float/pixel, lifted NDC depth

    // Monotonic counter incremented when base renderer writes new pixels (0 = unversioned / always upload).
    uint64_t baseGeneration = 0;

    // Future-proofing for Phase 2 animation coherence (unused for stills).
    int frameIndex = 0;
    const std::vector<float>* prevStylizedColor = nullptr;

    void reset(int w, int h)
    {
        width = w;
        height = h;
        baseGeneration = 0;
        const size_t n = size_t(w) * size_t(h);
        color.assign(n * 4, 0.0f);
        albedo.assign(n * 3, 0.0f);
        normal.assign(n * 3, 0.0f);
        depth.assign(n, 1.0f);
        directDiffuse.assign(n * 3, 0.0f);
        indirectDiffuse.assign(n * 3, 0.0f);
        specular.assign(n * 3, 0.0f);
        primId.assign(n, -1);
        instanceId.clear();
        objectStyles = {};
        volumeIds.clear();
        linesColor.clear();
        linesDepth.clear();
    }
};

// Result of a full-frame stylizer pass: 4 floats/pixel, premultiplied linear RGBA.
struct StylizedResult
{
    int width = 0;
    int height = 0;
    std::vector<float> color;
    std::string error;
    bool ok = false;
};

// The id of smoke in settled ids. styleKernels.metal has the same number.
inline constexpr int32_t kVolumeId = -2;

// The ids and depths that the styles look for the edges of objects in. A path tracer says of a pixel what its first ray met: in
// smoke that is a point of the smoke or something behind it, by chance, so the ids of thin smoke are noise and every
// pixel would be an edge. Here smoke is an area with the id kVolumeId where most rays around met it, and elsewhere
// its pixels have the id and the depth of what is behind it. An object that is clearly in front of smoke nearby has the id
// -3 - primId: only that one has an edge against smoke. All other ids stay as they are.
//
// `from`, if there is one, gets for each pixel the one that has met what is there now.
void settleVolumes(const StyleBuffers& buffers, std::vector<int32_t>* primId, std::vector<float>* depth,
                   std::vector<int32_t>* from = nullptr);

// Composites usdcc_npr_core's premultiplied linear lines over a premultiplied linear base image,
// scaled by `lineMix` in [0, 1]. Output is written into `rgba` in place.
void compositeLinesOver(const std::vector<float>& linesColor, float lineMix, std::vector<float>* rgba);

// Fast parallel bilinear upsample of premultiplied linear RGBA (for interactive half-res previews).
void upsampleRgbaBilinear(const std::vector<float>& src, int srcW, int srcH, int dstW, int dstH,
                          std::vector<float>* dst);

}  // namespace usdcc_npr
