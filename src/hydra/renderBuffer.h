// An AOV buffer in host memory, which every Hydra host can show.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/renderBuffer.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprRenderBuffer final : public HdRenderBuffer
{
public:
    explicit HdUsdccNprRenderBuffer(SdfPath const& id);
    ~HdUsdccNprRenderBuffer() override;

    // Both stop the render, which writes here.
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;
    void Finalize(HdRenderParam* renderParam) override;

    bool Allocate(GfVec3i const& dimensions, HdFormat format, bool multiSampled) override;

    unsigned int GetWidth() const override { return _width; }
    unsigned int GetHeight() const override { return _height; }
    unsigned int GetDepth() const override { return 1; }
    HdFormat GetFormat() const override { return _format; }
    bool IsMultiSampled() const override { return _multiSampled; }

    // What was written last. It stays as it is until all have unmapped it.
    void* Map() override
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_mappers++ == 0 && _hasWritten)
        {
            _data.swap(_written);
            _hasWritten = false;
        }
        return _data.data();
    }
    void Unmap() override { --_mappers; }
    bool IsMapped() const override { return _mappers.load() > 0; }

    void Resolve() override {}
    bool IsConverged() const override { return _converged.load(); }
    void SetConverged(bool converged) { _converged.store(converged); }

    // Write the whole buffer from `components` values a pixel, converted to its format. Channels
    // the source lacks become 0.
    void WriteFloats(const float* source, int components);
    void WriteInts(const int32_t* source);

private:
    void _Deallocate() override;
    // For the next one to map: a host may be reading the image before.
    void _Give(std::vector<uint8_t>* data);

    unsigned int _width = 0;
    unsigned int _height = 0;
    HdFormat _format = HdFormatInvalid;
    bool _multiSampled = false;
    std::vector<uint8_t> _data;
    std::mutex _mutex;
    std::vector<uint8_t> _written;
    bool _hasWritten = false;
    std::atomic<int> _mappers{0};
    std::atomic<bool> _converged{false};
};

PXR_NAMESPACE_CLOSE_SCOPE
