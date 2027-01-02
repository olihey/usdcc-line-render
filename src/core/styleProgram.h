// The full-frame styles: which kernels make each of them, in what order and with which settings. The same for every
// device.
#pragma once

#include "core/styleDevice.h"
#include "core/styleFrame.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace usdcc_npr {

class StyleProgram
{
public:
    explicit StyleProgram(std::unique_ptr<StyleDevice> device);

    // As stylizeWhole() in styleBackend.h. One frame at a time: others wait for it.
    StylizedResult stylize(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                           const std::string& resourceDir, bool compositeLines, const std::function<bool()>& cancelled);

private:
    static constexpr int kMaxLevels = 4;

    // The painted example of StyLit, in several sizes.
    struct StylitSource
    {
        std::string exemplarPath;
        double exemplarTime = 0.0;
        std::string guidePath;
        double guideTime = 0.0;
        int baseSize = 0;
        // Whether there is more of it than the largest picture.
        bool isBuilt = false;
        std::array<uint32_t, kMaxLevels> w{};
        std::array<uint32_t, kMaxLevels> h{};
        std::array<DeviceBufferPtr, kMaxLevels> style;
        std::array<DeviceBufferPtr, kMaxLevels> g0;
        std::array<DeviceBufferPtr, kMaxLevels> g1;
        DeviceBufferPtr customGuide;
        DeviceBufferPtr occ;
        DeviceBufferPtr occBlur;
        DeviceBufferPtr counts;
    };
    struct StylitTarget
    {
        size_t pixels = 0;
        DeviceBufferPtr g0, g1, synthA, synthB, nnf;
    };

    void _EnsurePool(size_t pixels);
    void _Upload(const StyleBuffers& buffers, bool needsLpes);
    bool _LoadStylitSource(const FrameStyleSettings& settings, const std::string& resourceDir, std::string* error);
    DeviceBufferPtr _LoadHalf4(const std::string& path, int size, std::string* error);
    void _BuildStylitSource();
    DeviceBufferPtr _AllocateHalf4(size_t pixels);

    std::mutex _mutex;
    std::unique_ptr<StyleDevice> _device;

    // Kept from frame to frame, and made anew only for a larger one.
    size_t _poolPixels = 0;
    DeviceBufferPtr _color, _depth, _normal, _primId, _albedo, _direct, _indirect, _specular, _lines, _out;
    DeviceBufferPtr _halfA, _halfB, _halfC;
    StylitSource _source;
    std::array<StylitTarget, kMaxLevels> _targets;

    // Which base render is in the buffers, so that another look of it needs no upload.
    uint64_t _uploadedGeneration = 0;
    int _uploadedWidth = 0;
    int _uploadedHeight = 0;
    bool _uploadedHasLpes = false;
};

}  // namespace usdcc_npr
