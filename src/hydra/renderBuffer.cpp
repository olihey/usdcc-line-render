#include "hydra/renderBuffer.h"

#include "hydra/renderParam.h"

#include <pxr/base/gf/half.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <cstring>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

void StoreComponent(uint8_t* dst, HdFormat componentFormat, float value)
{
    switch (componentFormat)
    {
    case HdFormatFloat32:
        std::memcpy(dst, &value, sizeof(float));
        break;
    case HdFormatFloat16:
    {
        const GfHalf half(value);
        std::memcpy(dst, &half, sizeof(GfHalf));
        break;
    }
    case HdFormatUNorm8:
        *dst = uint8_t(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
        break;
    default:
        break;
    }
}

}  // namespace

HdUsdccNprRenderBuffer::HdUsdccNprRenderBuffer(SdfPath const& id) : HdRenderBuffer(id) {}

HdUsdccNprRenderBuffer::~HdUsdccNprRenderBuffer() = default;

void HdUsdccNprRenderBuffer::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits)
{
    if (*dirtyBits & DirtyDescription)
        static_cast<HdUsdccNprRenderParam*>(renderParam)->StopRender();
    HdRenderBuffer::Sync(sceneDelegate, renderParam, dirtyBits);
}

void HdUsdccNprRenderBuffer::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUsdccNprRenderParam*>(renderParam)->StopRender();
    HdRenderBuffer::Finalize(renderParam);
}

bool HdUsdccNprRenderBuffer::Allocate(GfVec3i const& dimensions, HdFormat format, bool multiSampled)
{
    _Deallocate();
    if (dimensions[2] != 1)
    {
        TF_WARN("usdcc NPR: render buffer %s asks for depth %d; only 2D buffers are supported", GetId().GetText(),
                dimensions[2]);
        return false;
    }
    _width = unsigned(std::max(dimensions[0], 0));
    _height = unsigned(std::max(dimensions[1], 0));
    _format = format;
    _multiSampled = multiSampled;
    _data.assign(size_t(_width) * _height * HdDataSizeOfFormat(format), 0);
    return true;
}

void HdUsdccNprRenderBuffer::_Deallocate()
{
    _width = 0;
    _height = 0;
    _format = HdFormatInvalid;
    _multiSampled = false;
    _data.clear();
    _data.shrink_to_fit();
    _written.clear();
    _written.shrink_to_fit();
    _hasWritten = false;
    _converged.store(false);
}

void HdUsdccNprRenderBuffer::WriteFloats(const float* source, int components)
{
    const HdFormat componentFormat = HdGetComponentFormat(_format);
    const size_t componentCount = HdGetComponentCount(_format);
    const size_t componentSize = HdDataSizeOfFormat(componentFormat);
    const size_t pixelSize = componentCount * componentSize;
    std::vector<uint8_t> data(size_t(_width) * _height * pixelSize);
    WorkParallelForN(size_t(_width) * _height, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
            for (size_t c = 0; c < componentCount; ++c)
                StoreComponent(data.data() + p * pixelSize + c * componentSize, componentFormat,
                               c < size_t(components) ? source[p * size_t(components) + c] : 0.0f);
    });
    _Give(&data);
}

void HdUsdccNprRenderBuffer::WriteInts(const int32_t* source)
{
    if (_format != HdFormatInt32)
    {
        TF_WARN("usdcc NPR: id buffer %s is not Int32", GetId().GetText());
        return;
    }
    const auto* bytes = reinterpret_cast<const uint8_t*>(source);
    std::vector<uint8_t> data(bytes, bytes + size_t(_width) * _height * sizeof(int32_t));
    _Give(&data);
}

void HdUsdccNprRenderBuffer::_Give(std::vector<uint8_t>* data)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _written.swap(*data);
    _hasWritten = true;
}

PXR_NAMESPACE_CLOSE_SCOPE
