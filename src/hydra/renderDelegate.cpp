#include "hydra/renderDelegate.h"

#include "hydra/instancer.h"
#include "hydra/lineStyle.h"
#include "hydra/material.h"
#include "hydra/mesh.h"
#include "hydra/renderBuffer.h"
#include "hydra/renderPass.h"
#include "hydra/renderSettings.h"
#ifdef ULR_WITH_OPENVDB
#include "hydra/volume.h"
#endif

#include <pxr/base/gf/vec4f.h>
#include <pxr/base/js/json.h>
#include <pxr/base/js/value.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/camera.h>
#include <pxr/imaging/hd/extComputation.h>
#include <pxr/imaging/hd/resourceRegistry.h>
#include <pxr/imaging/hd/tokens.h>

#include <fstream>
#include <map>
#include <string>
#include <utility>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PRIVATE_TOKENS(_tokens, (writeSvg)(writeVolumes)(file)(mtlx));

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
    static const TfTokenVector types = {
        HdPrimTypeTokens->mesh,
#ifdef ULR_WITH_OPENVDB
        HdPrimTypeTokens->volume,
#endif
    };
    return types;
}

TfTokenVector const& HdUlrRenderDelegate::GetSupportedSprimTypes() const
{
    static const TfTokenVector types = {HdPrimTypeTokens->camera, HdPrimTypeTokens->extComputation,
                                        HdPrimTypeTokens->material, HdUlrLineTokens->lineStyle};
    return types;
}

TfTokenVector const& HdUlrRenderDelegate::GetSupportedBprimTypes() const
{
    static const TfTokenVector types = {
        HdPrimTypeTokens->renderBuffer,
#ifdef ULR_WITH_OPENVDB
        HdUlrFieldType(),
#endif
    };
    return types;
}

HdRenderSettingDescriptorList HdUlrRenderDelegate::GetRenderSettingDescriptors() const
{
    return HdUlrSettingDescriptors();
}

HdAovDescriptor HdUlrRenderDelegate::GetDefaultAovDescriptor(TfToken const& name) const
{
    if (name == HdAovTokens->color || name == HdUlrAovTokens->reflection || name == HdUlrAovTokens->direct)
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
    // What a volume without a `line:volume:strength` or `line:volume:hottest` got, by its path: with these numbers it
    // stays the same.
    const auto byPath = [](std::map<SdfPath, double> const& numbers) {
        VtDictionary all;
        for (auto const& [id, number] : numbers)
            all[id.GetString()] = VtValue(number);
        return VtValue(all);
    };
    return {{"instances", VtValue(int(stats.instances))},
            {"segments", VtValue(int(stats.segments))},
            {"strokes", VtValue(int(stats.strokes))},
            {"built", VtValue(int(stats.built))},
            {"motionLines", VtValue(int(stats.motionLines))},
            {"multiples", VtValue(int(stats.multiples))},
            {"mirrors", VtValue(int(stats.mirrors))},
            {"volumes", VtValue(int(stats.volumes.volumes))},
            {"volumeStrokes", VtValue(int(stats.volumes.carried))},
            {"volumeStrokesNew", VtValue(int(stats.volumes.fresh))},
            {"volumesAnew", VtValue(int(stats.volumes.anew))},
            {"volumeStrengths", byPath(stats.volumes.strengths)},
            {"volumeHottest", byPath(stats.volumes.hottest)},
            {"materialsRead", VtValue(_renderParam->GetReadMaterials())},
            {"seconds", VtValue(stats.seconds)}};
}

HdCommandDescriptors HdUlrRenderDelegate::GetCommandDescriptors() const
{
    const HdCommandArgDescriptors file = {HdCommandArgDescriptor(_tokens->file, VtValue(std::string()))};
    return {HdCommandDescriptor(_tokens->writeSvg, "Write SVG", file),
            HdCommandDescriptor(_tokens->writeVolumes, "Write Numbers of Volumes", file)};
}

bool HdUlrRenderDelegate::InvokeCommand(TfToken const& command, HdCommandArgs const& args)
{
    std::string file = VtDictionaryGet<std::string>(args, _tokens->file.GetString(), VtDefault = std::string());
    if (command == _tokens->writeVolumes)
        return _WriteVolumes(file);
    if (command != _tokens->writeSvg)
        return false;
    if (file.empty())
        file = GetRenderSetting(HdUlrSettingsTokens->svgFile, std::string());
    if (file.empty())
    {
        TF_WARN("usdcc Line: set the file to write the SVG to in the setting '%s'",
                HdUlrSettingsTokens->svgFile.GetText());
        return false;
    }
    // The render thread uses the same scene. It starts its frame again if it was at work.
    const bool isRendering = _renderThread.IsRendering();
    _renderThread.StopRender();
    const bool isWritten = _job.WriteSvg(file);
    if (isRendering)
        _renderThread.StartRender();
    return isWritten;
}

bool HdUlrRenderDelegate::_WriteVolumes(std::string const& file) const
{
    if (file.empty())
    {
        TF_WARN("usdcc Line: writeVolumes needs the file to write to");
        return false;
    }
    const ulr::RenderStats stats = _job.GetStats();
    JsObject volumes;
    for (auto const& [id, strength] : stats.volumes.strengths)
    {
        JsObject volume = {{"strength", JsValue(strength)}};
        if (const auto hottest = stats.volumes.hottest.find(id); hottest != stats.volumes.hottest.end())
            volume["hottest"] = JsValue(hottest->second);
        volumes[id.GetString()] = JsValue(std::move(volume));
    }
    std::ofstream out(file, std::ios::trunc);
    if (out)
        JsWriteToStream(JsValue(JsObject{{"volumes", JsValue(std::move(volumes))}}), out);
    out.close();
    if (!out)
        TF_WARN("usdcc Line: can't write '%s'", file.c_str());
    return bool(out);
}

TfToken HdUlrRenderDelegate::GetMaterialBindingPurpose() const
{
    return HdTokens->full;
}

TfTokenVector HdUlrRenderDelegate::GetMaterialRenderContexts() const
{
    return {_tokens->mtlx, TfToken()};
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
#ifdef ULR_WITH_OPENVDB
    if (typeId == HdPrimTypeTokens->volume)
        return new HdUlrVolume(rprimId);
#endif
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
    if (typeId == HdPrimTypeTokens->extComputation)
        return new HdExtComputation(sprimId);
    if (typeId == HdPrimTypeTokens->material)
        return new HdUlrMaterial(sprimId);
    if (typeId == HdUlrLineTokens->lineStyle)
        return new HdUlrLineStyle(sprimId);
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
#ifdef ULR_WITH_OPENVDB
    if (typeId == HdUlrFieldType())
        return new HdUlrField(bprimId);
#endif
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
