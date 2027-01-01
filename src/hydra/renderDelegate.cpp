#include "hydra/renderDelegate.h"

#include "hydra/curves.h"
#include "hydra/frameStyle.h"
#include "hydra/instancer.h"
#include "hydra/lineStyle.h"
#include "hydra/material.h"
#include "hydra/mesh.h"
#include "hydra/renderBuffer.h"
#include "hydra/renderPass.h"
#include "hydra/renderSettings.h"
#ifdef USDCC_NPR_WITH_OPENVDB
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

HdUsdccNprRenderDelegate::HdUsdccNprRenderDelegate()
{
    _Initialize();
}

HdUsdccNprRenderDelegate::HdUsdccNprRenderDelegate(HdRenderSettingsMap const& settingsMap)
    : HdRenderDelegate(settingsMap)
{
    _Initialize();
}

void HdUsdccNprRenderDelegate::_Initialize()
{
    _PopulateDefaultSettings(HdUsdccNprSettingDescriptors());
    _resourceRegistry = std::make_shared<HdResourceRegistry>();
    _renderParam = std::make_unique<HdUsdccNprRenderParam>(&_scene, &_renderThread);
    _renderThread.SetRenderCallback([this] { _job.Run(&_renderThread); });
    _renderThread.StartThread();
}

HdUsdccNprRenderDelegate::~HdUsdccNprRenderDelegate()
{
    _renderThread.StopThread();
}

TfTokenVector const& HdUsdccNprRenderDelegate::GetSupportedRprimTypes() const
{
    static const TfTokenVector types = {
        HdPrimTypeTokens->mesh,
        HdPrimTypeTokens->basisCurves,
#ifdef USDCC_NPR_WITH_OPENVDB
        HdPrimTypeTokens->volume,
#endif
    };
    return types;
}

TfTokenVector const& HdUsdccNprRenderDelegate::GetSupportedSprimTypes() const
{
    static const TfTokenVector types = {HdPrimTypeTokens->camera, HdPrimTypeTokens->extComputation,
                                        HdPrimTypeTokens->material, HdUsdccNprLineTokens->lineStyle,
                                        HdUsdccNprLineTokens->frameStyle};
    return types;
}

TfTokenVector const& HdUsdccNprRenderDelegate::GetSupportedBprimTypes() const
{
    static const TfTokenVector types = {
        HdPrimTypeTokens->renderBuffer,
#ifdef USDCC_NPR_WITH_OPENVDB
        HdUsdccNprFieldType(),
#endif
    };
    return types;
}

HdRenderSettingDescriptorList HdUsdccNprRenderDelegate::GetRenderSettingDescriptors() const
{
    return HdUsdccNprSettingDescriptors();
}

HdAovDescriptor HdUsdccNprRenderDelegate::GetDefaultAovDescriptor(TfToken const& name) const
{
    if (name == HdAovTokens->color || name == HdUsdccNprAovTokens->reflection || name == HdUsdccNprAovTokens->direct)
        return HdAovDescriptor(HdFormatFloat16Vec4, false, VtValue(GfVec4f(0.0f)));
    if (name == HdAovTokens->depth)
        return HdAovDescriptor(HdFormatFloat32, false, VtValue(1.0f));
    if (name == HdAovTokens->primId || name == HdAovTokens->instanceId || name == HdAovTokens->elementId)
        return HdAovDescriptor(HdFormatInt32, false, VtValue(-1));
    return HdAovDescriptor();
}

VtDictionary HdUsdccNprRenderDelegate::GetRenderStats() const
{
    const usdcc_npr::RenderStats stats = _job.GetStats();
    // What a volume without a `npr:volume:strength` or `npr:volume:hottest` got, by its path: with these numbers it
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
            {"surfaceMarks", VtValue(int(stats.surfaceMarks))},
            {"strands", VtValue(int(stats.strands.strands))},
            {"strandsDrawn", VtValue(int(stats.strands.drawn))},
            {"strandStrokes", VtValue(int(stats.strands.strokes))},
            {"tufts", VtValue(int(stats.tufts.tufts))},
            {"tuftStrokes", VtValue(int(stats.tufts.strokes))},
            {"volumes", VtValue(int(stats.volumes.volumes))},
            {"volumeMarks", VtValue(int(stats.volumes.marks))},
            {"volumeStrokes", VtValue(int(stats.volumes.carried))},
            {"volumeStrokesNew", VtValue(int(stats.volumes.fresh))},
            {"volumesAnew", VtValue(int(stats.volumes.anew))},
            {"volumeStrengths", byPath(stats.volumes.strengths)},
            {"volumeHottest", byPath(stats.volumes.hottest)},
            {"materialsRead", VtValue(_renderParam->GetReadMaterials())},
            {"baseSamples", VtValue(_baseRenderer.GetSamples())},
            {"roughFrames", VtValue(_job.GetRoughFrames())},
            {"seconds", VtValue(stats.seconds)}};
}

HdCommandDescriptors HdUsdccNprRenderDelegate::GetCommandDescriptors() const
{
    const HdCommandArgDescriptors file = {HdCommandArgDescriptor(_tokens->file, VtValue(std::string()))};
    return {HdCommandDescriptor(_tokens->writeSvg, "Write SVG", file),
            HdCommandDescriptor(_tokens->writeVolumes, "Write Numbers of Volumes", file)};
}

bool HdUsdccNprRenderDelegate::InvokeCommand(TfToken const& command, HdCommandArgs const& args)
{
    std::string file = VtDictionaryGet<std::string>(args, _tokens->file.GetString(), VtDefault = std::string());
    if (command == _tokens->writeVolumes)
        return _WriteVolumes(file);
    if (command != _tokens->writeSvg)
        return false;
    if (file.empty())
        file = GetRenderSetting(HdUsdccNprSettingsTokens->svgFile, std::string());
    if (file.empty())
    {
        TF_WARN("usdcc NPR: set the file to write the SVG to in the setting '%s'",
                HdUsdccNprSettingsTokens->svgFile.GetText());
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

bool HdUsdccNprRenderDelegate::_WriteVolumes(std::string const& file) const
{
    if (file.empty())
    {
        TF_WARN("usdcc NPR: writeVolumes needs the file to write to");
        return false;
    }
    const usdcc_npr::RenderStats stats = _job.GetStats();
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
        TF_WARN("usdcc NPR: can't write '%s'", file.c_str());
    return bool(out);
}

TfToken HdUsdccNprRenderDelegate::GetMaterialBindingPurpose() const
{
    return HdTokens->full;
}

TfTokenVector HdUsdccNprRenderDelegate::GetMaterialRenderContexts() const
{
    return {_tokens->mtlx, TfToken()};
}

HdRenderPassSharedPtr HdUsdccNprRenderDelegate::CreateRenderPass(HdRenderIndex* index,
                                                                 HdRprimCollection const& collection)
{
    return std::make_shared<HdUsdccNprRenderPass>(index, collection, _renderParam.get(), &_renderThread, &_job,
                                                  &_baseRenderer);
}

void HdUsdccNprRenderDelegate::SetTerminalSceneIndex(HdSceneIndexBaseRefPtr const& terminalSceneIndex)
{
    _baseRenderer.SetTerminalSceneIndex(terminalSceneIndex);
}

HdInstancer* HdUsdccNprRenderDelegate::CreateInstancer(HdSceneDelegate* delegate, SdfPath const& id)
{
    return new HdUsdccNprInstancer(delegate, id);
}

void HdUsdccNprRenderDelegate::DestroyInstancer(HdInstancer* instancer)
{
    delete instancer;
}

HdRprim* HdUsdccNprRenderDelegate::CreateRprim(TfToken const& typeId, SdfPath const& rprimId)
{
    if (typeId == HdPrimTypeTokens->mesh)
        return new HdUsdccNprMesh(rprimId);
    if (typeId == HdPrimTypeTokens->basisCurves)
        return new HdUsdccNprCurves(rprimId);
#ifdef USDCC_NPR_WITH_OPENVDB
    if (typeId == HdPrimTypeTokens->volume)
        return new HdUsdccNprVolume(rprimId);
#endif
    TF_CODING_ERROR("Unknown rprim type %s", typeId.GetText());
    return nullptr;
}

void HdUsdccNprRenderDelegate::DestroyRprim(HdRprim* rprim)
{
    delete rprim;
}

HdSprim* HdUsdccNprRenderDelegate::CreateSprim(TfToken const& typeId, SdfPath const& sprimId)
{
    if (typeId == HdPrimTypeTokens->camera)
        return new HdCamera(sprimId);
    if (typeId == HdPrimTypeTokens->extComputation)
        return new HdExtComputation(sprimId);
    if (typeId == HdPrimTypeTokens->material)
        return new HdUsdccNprMaterial(sprimId);
    if (typeId == HdUsdccNprLineTokens->lineStyle)
        return new HdUsdccNprLineStyle(sprimId);
    if (typeId == HdUsdccNprLineTokens->frameStyle)
        return new HdUsdccNprFrameStyle(sprimId);
    TF_CODING_ERROR("Unknown sprim type %s", typeId.GetText());
    return nullptr;
}

HdSprim* HdUsdccNprRenderDelegate::CreateFallbackSprim(TfToken const& typeId)
{
    return CreateSprim(typeId, SdfPath::EmptyPath());
}

void HdUsdccNprRenderDelegate::DestroySprim(HdSprim* sprim)
{
    delete sprim;
}

HdBprim* HdUsdccNprRenderDelegate::CreateBprim(TfToken const& typeId, SdfPath const& bprimId)
{
    if (typeId == HdPrimTypeTokens->renderBuffer)
        return new HdUsdccNprRenderBuffer(bprimId);
#ifdef USDCC_NPR_WITH_OPENVDB
    if (typeId == HdUsdccNprFieldType())
        return new HdUsdccNprField(bprimId);
#endif
    TF_CODING_ERROR("Unknown bprim type %s", typeId.GetText());
    return nullptr;
}

HdBprim* HdUsdccNprRenderDelegate::CreateFallbackBprim(TfToken const& typeId)
{
    return CreateBprim(typeId, SdfPath::EmptyPath());
}

void HdUsdccNprRenderDelegate::DestroyBprim(HdBprim* bprim)
{
    delete bprim;
}

PXR_NAMESPACE_CLOSE_SCOPE
