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

HdUlrRenderBuffer::HdUlrRenderBuffer(SdfPath const& id)
    : HdRenderBuffer(id)
{
}

HdUlrRenderBuffer::~HdUlrRenderBuffer() = default;

void HdUlrRenderBuffer::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits)
{
    if (*dirtyBits & DirtyDescription)
        static_cast<HdUlrRenderParam*>(renderParam)->EditScene();
    HdRenderBuffer::Sync(sceneDelegate, renderParam, dirtyBits);
}

void HdUlrRenderBuffer::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene();
    HdRenderBuffer::Finalize(renderParam);
}

bool HdUlrRenderBuffer::Allocate(GfVec3i const& dimensions, HdFormat format, bool multiSampled)
{
    _Deallocate();
    if (dimensions[2] != 1)
    {
        TF_WARN("usdcc Line: render buffer %s asks for depth %d; only 2D buffers are supported",
                GetId().GetText(), dimensions[2]);
        return false;
    }
    _width = unsigned(std::max(dimensions[0], 0));
    _height = unsigned(std::max(dimensions[1], 0));
    _format = format;
    _multiSampled = multiSampled;
    _data.assign(size_t(_width) * _height * HdDataSizeOfFormat(format), 0);
    return true;
}

void HdUlrRenderBuffer::_Deallocate()
{
    _width = 0;
    _height = 0;
    _format = HdFormatInvalid;
    _multiSampled = false;
    _data.clear();
    _data.shrink_to_fit();
    _converged.store(false);
}

void HdUlrRenderBuffer::WriteFloats(const float* source, int components)
{
    const HdFormat componentFormat = HdGetComponentFormat(_format);
    const size_t componentCount = HdGetComponentCount(_format);
    const size_t componentSize = HdDataSizeOfFormat(componentFormat);
    const size_t pixelSize = componentCount * componentSize;
    WorkParallelForN(size_t(_width) * _height, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
            for (size_t c = 0; c < componentCount; ++c)
                StoreComponent(_data.data() + p * pixelSize + c * componentSize, componentFormat,
                               c < size_t(components) ? source[p * size_t(components) + c] : 0.0f);
    });
}

void HdUlrRenderBuffer::WriteInts(const int32_t* source)
{
    if (_format != HdFormatInt32)
    {
        TF_WARN("usdcc Line: id buffer %s is not Int32", GetId().GetText());
        return;
    }
    if (!_data.empty())
        std::memcpy(_data.data(), source, _data.size());
}

PXR_NAMESPACE_CLOSE_SCOPE
