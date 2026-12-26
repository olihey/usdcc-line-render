#include "hydra/renderDelegate.h"

#include "hydra/instancer.h"
#include "hydra/mesh.h"
#include "hydra/renderBuffer.h"
#include "hydra/renderPass.h"
#include "hydra/renderSettings.h"

#include <pxr/base/gf/vec4f.h>
#include <pxr/imaging/hd/camera.h>
#include <pxr/imaging/hd/resourceRegistry.h>
#include <pxr/imaging/hd/tokens.h>

PXR_NAMESPACE_OPEN_SCOPE

HdUlrRenderDelegate::HdUlrRenderDelegate()
{
    _Initialize();
}

HdUlrRenderDelegate::HdUlrRenderDelegate(HdRenderSettingsMap const& settingsMap)
    : HdRenderDelegate(settingsMap)
{
    _Initialize();
}

void HdUlrRenderDelegate::_Initialize()
{
    _PopulateDefaultSettings(HdUlrSettingDescriptors());
    _resourceRegistry = std::make_shared<HdResourceRegistry>();
    _renderParam = std::make_unique<HdUlrRenderParam>(&_scene, &_renderThread);
    _renderThread.SetRenderCallback([this] { _job.Run(&_renderThread); });
    _renderThread.StartThread();
}

HdUlrRenderDelegate::~HdUlrRenderDelegate()
{
    _renderThread.StopThread();
}

TfTokenVector const& HdUlrRenderDelegate::GetSupportedRprimTypes() const
{
    static const TfTokenVector types = {HdPrimTypeTokens->mesh};
    return types;
}

TfTokenVector const& HdUlrRenderDelegate::GetSupportedSprimTypes() const
{
    static const TfTokenVector types = {HdPrimTypeTokens->camera};
    return types;
}

TfTokenVector const& HdUlrRenderDelegate::GetSupportedBprimTypes() const
{
    static const TfTokenVector types = {HdPrimTypeTokens->renderBuffer};
    return types;
}

HdRenderSettingDescriptorList HdUlrRenderDelegate::GetRenderSettingDescriptors() const
{
    return HdUlrSettingDescriptors();
}

HdAovDescriptor HdUlrRenderDelegate::GetDefaultAovDescriptor(TfToken const& name) const
{
    if (name == HdAovTokens->color)
        return HdAovDescriptor(HdFormatFloat16Vec4, false, VtValue(GfVec4f(0.0f)));
    if (name == HdAovTokens->depth)
        return HdAovDescriptor(HdFormatFloat32, false, VtValue(1.0f));
    if (name == HdAovTokens->primId || name == HdAovTokens->instanceId || name == HdAovTokens->elementId)
        return HdAovDescriptor(HdFormatInt32, false, VtValue(-1));
    return HdAovDescriptor();
}

VtDictionary HdUlrRenderDelegate::GetRenderStats() const
{
    const ulr::RenderStats stats = _job.GetStats();
    return {{"instances", VtValue(int(stats.instances))},
            {"segments", VtValue(int(stats.segments))},
            {"seconds", VtValue(stats.seconds)}};
}

HdRenderPassSharedPtr HdUlrRenderDelegate::CreateRenderPass(HdRenderIndex* index,
                                                            HdRprimCollection const& collection)
{
    return std::make_shared<HdUlrRenderPass>(index, collection, _renderParam.get(), &_renderThread, &_job);
}

HdInstancer* HdUlrRenderDelegate::CreateInstancer(HdSceneDelegate* delegate, SdfPath const& id)
{
    return new HdUlrInstancer(delegate, id);
}

void HdUlrRenderDelegate::DestroyInstancer(HdInstancer* instancer)
{
    delete instancer;
}

HdRprim* HdUlrRenderDelegate::CreateRprim(TfToken const& typeId, SdfPath const& rprimId)
{
    if (typeId == HdPrimTypeTokens->mesh)
        return new HdUlrMesh(rprimId);
    TF_CODING_ERROR("Unknown rprim type %s", typeId.GetText());
    return nullptr;
}

void HdUlrRenderDelegate::DestroyRprim(HdRprim* rprim)
{
    delete rprim;
}

HdSprim* HdUlrRenderDelegate::CreateSprim(TfToken const& typeId, SdfPath const& sprimId)
{
    if (typeId == HdPrimTypeTokens->camera)
        return new HdCamera(sprimId);
    TF_CODING_ERROR("Unknown sprim type %s", typeId.GetText());
    return nullptr;
}

HdSprim* HdUlrRenderDelegate::CreateFallbackSprim(TfToken const& typeId)
{
    return CreateSprim(typeId, SdfPath::EmptyPath());
}

void HdUlrRenderDelegate::DestroySprim(HdSprim* sprim)
{
    delete sprim;
}

HdBprim* HdUlrRenderDelegate::CreateBprim(TfToken const& typeId, SdfPath const& bprimId)
{
    if (typeId == HdPrimTypeTokens->renderBuffer)
        return new HdUlrRenderBuffer(bprimId);
    TF_CODING_ERROR("Unknown bprim type %s", typeId.GetText());
    return nullptr;
}

HdBprim* HdUlrRenderDelegate::CreateFallbackBprim(TfToken const& typeId)
{
    return CreateBprim(typeId, SdfPath::EmptyPath());
}

void HdUlrRenderDelegate::DestroyBprim(HdBprim* bprim)
{
    delete bprim;
}

PXR_NAMESPACE_CLOSE_SCOPE
