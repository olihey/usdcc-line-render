// A render delegate that draws nothing and prints what each of its prims is given.
//
// It is a classic HdRenderDelegate, as the plan recommends, and it shows the second half of
// the hand-off: line sets, line styles, materials and render settings arrive as sprims and
// bprims, meshes as rprims, and each one reads its "line" container from the terminal scene
// index during Sync.
//
// The scene index plugin at the end is loaded with this renderer only. It marks a prim's
// primvars dirty whenever its "line" container changes, which is what makes Hydra sync a
// mesh again: the change tracker has no dirty bit for a container it doesn't know.

#include <pxr/base/arch/env.h>
#include <pxr/base/tf/envSetting.h>
#include <pxr/base/tf/getenv.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/tf/token.h>
#include <pxr/imaging/hd/bprim.h>
#include <pxr/imaging/hd/changeTracker.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/dependencyForwardingSceneIndex.h>
#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/geomSubsetSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/mesh.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/renderPass.h>
#include <pxr/imaging/hd/renderSettings.h>
#include <pxr/imaging/hd/renderSettingsSchema.h>
#include <pxr/imaging/hd/rendererPlugin.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/imaging/hd/resourceRegistry.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/sceneIndexPlugin.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/sprim.h>
#include <pxr/imaging/hd/tokens.h>

#include <iostream>
#include <memory>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

const TfToken lineToken("line");
const TfToken collectionsToken("collections");
const TfToken lineSetToken("lineSet");
const TfToken lineStyleToken("lineStyle");
const std::string linePrimvarPrefix("line:");
const char* const rendererDisplayName = "LineSpike";

// Prints one named child of a prim's data source, if the prim has it.
void printContainer(const HdSceneIndexPrim& prim, const TfToken& name)
{
    if (!prim.dataSource) {
        return;
    }
    if (const HdDataSourceBaseHandle child = prim.dataSource->Get(name)) {
        std::cout << "    [" << name.GetString() << "]\n";
        HdDebugPrintDataSource(std::cout, child, 3);
    }
}

HdSceneIndexPrim terminalPrim(HdSceneDelegate* sceneDelegate, const SdfPath& id)
{
    const HdSceneIndexBaseRefPtr terminal = sceneDelegate->GetRenderIndex().GetTerminalSceneIndex();
    return terminal ? terminal->GetPrim(id) : HdSceneIndexPrim();
}

class LineSpikeMesh final : public HdMesh
{
public:
    explicit LineSpikeMesh(const SdfPath& id) : HdMesh(id) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override { return HdChangeTracker::AllDirty; }

    void Sync(
        HdSceneDelegate* sceneDelegate,
        HdRenderParam* renderParam,
        HdDirtyBits* dirtyBits,
        const TfToken& reprToken) override
    {
        const SdfPath& id = GetId();
        std::cout << "SYNC mesh " << id.GetString() << "\n    dirty: "
                  << HdChangeTracker::StringifyDirtyBits(*dirtyBits) << "\n";

        // What the classic scene delegate API offers.
        const HdMeshTopology topology = GetMeshTopology(sceneDelegate);
        std::cout << "    topology: " << topology.GetNumFaces() << " faces, "
                  << topology.GetGeomSubsets().size() << " geom subsets through HdMeshTopology\n";
        for (const HdGeomSubset& subset : topology.GetGeomSubsets()) {
            std::cout << "      subset " << subset.id.GetName() << ": " << subset.indices.size()
                      << " indices\n";
        }
        for (const HdInterpolation interpolation :
            {HdInterpolationConstant, HdInterpolationVertex}) {
            for (const HdPrimvarDescriptor& primvar :
                sceneDelegate->GetPrimvarDescriptors(id, interpolation)) {
                if (!TfStringStartsWith(primvar.name.GetString(), linePrimvarPrefix)) {
                    continue;
                }
                std::cout << "    primvar " << primvar.name.GetString() << " (elementSize "
                          << primvar.elementSize << "): " << sceneDelegate->Get(id, primvar.name)
                          << "\n";
            }
        }

        // What only the scene index offers.
        const HdSceneIndexBaseRefPtr terminal =
            sceneDelegate->GetRenderIndex().GetTerminalSceneIndex();
        printContainer(terminal->GetPrim(id), lineToken);
        for (const SdfPath& childPath : terminal->GetChildPrimPaths(id)) {
            const HdSceneIndexPrim child = terminal->GetPrim(childPath);
            if (child.primType != HdPrimTypeTokens->geomSubset) {
                continue;
            }
            std::cout << "    child subset " << childPath.GetName() << ":";
            const HdGeomSubsetSchema schema = HdGeomSubsetSchema::GetFromParent(child.dataSource);
            if (const HdIntArrayDataSourceHandle indices = schema.GetIndices()) {
                std::cout << " indices " << indices->GetTypedValue(0.0f);
            }
            std::cout << "\n";
            printContainer(child, lineToken);
        }

        *dirtyBits &= HdChangeTracker::Varying;
    }

protected:
    void _InitRepr(const TfToken& reprToken, HdDirtyBits* dirtyBits) override {}
    HdDirtyBits _PropagateDirtyBits(HdDirtyBits bits) const override { return bits; }
};

// Stands for a line set, a line style or a material.
class LineSpikeSprim final : public HdSprim
{
public:
    LineSpikeSprim(const TfToken& type, const SdfPath& id) : HdSprim(id), _type(type) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override { return HdChangeTracker::AllDirty; }

    void Sync(
        HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override
    {
        std::cout << "SYNC " << _type.GetString() << " " << GetId().GetString() << "\n";
        const HdSceneIndexPrim prim = terminalPrim(sceneDelegate, GetId());
        printContainer(prim, lineToken);
        printContainer(prim, collectionsToken);
        *dirtyBits = HdChangeTracker::Clean;
    }

private:
    TfToken _type;
};

class LineSpikeRenderSettings final : public HdRenderSettings
{
public:
    explicit LineSpikeRenderSettings(const SdfPath& id) : HdRenderSettings(id) {}

protected:
    void _Sync(
        HdSceneDelegate* sceneDelegate,
        HdRenderParam* renderParam,
        const HdDirtyBits* dirtyBits) override
    {
        std::cout << "SYNC renderSettings " << GetId().GetString() << "\n";
        for (const auto& [name, value] : GetNamespacedSettings()) {
            std::cout << "    namespaced setting " << name << " = " << value << "\n";
        }
        printContainer(terminalPrim(sceneDelegate, GetId()), lineToken);
    }
};

class LineSpikeRenderPass final : public HdRenderPass
{
public:
    LineSpikeRenderPass(HdRenderIndex* index, const HdRprimCollection& collection)
        : HdRenderPass(index, collection)
    {
    }

protected:
    void _Execute(
        const HdRenderPassStateSharedPtr& renderPassState, const TfTokenVector& renderTags) override
    {
    }
};

class LineSpikeRenderDelegate final : public HdRenderDelegate
{
public:
    LineSpikeRenderDelegate() : _resourceRegistry(std::make_shared<HdResourceRegistry>()) {}

    const TfTokenVector& GetSupportedRprimTypes() const override
    {
        static const TfTokenVector types = {HdPrimTypeTokens->mesh};
        return types;
    }
    const TfTokenVector& GetSupportedSprimTypes() const override
    {
        static const TfTokenVector types = {
            lineSetToken, lineStyleToken, HdPrimTypeTokens->material};
        return types;
    }
    const TfTokenVector& GetSupportedBprimTypes() const override
    {
        static const TfTokenVector types = {HdPrimTypeTokens->renderSettings};
        return types;
    }

    HdResourceRegistrySharedPtr GetResourceRegistry() const override { return _resourceRegistry; }
    void CommitResources(HdChangeTracker* tracker) override {}

    HdRenderPassSharedPtr CreateRenderPass(
        HdRenderIndex* index, const HdRprimCollection& collection) override
    {
        return std::make_shared<LineSpikeRenderPass>(index, collection);
    }

    HdRprim* CreateRprim(const TfToken& typeId, const SdfPath& rprimId) override
    {
        std::cout << "CREATE rprim " << typeId.GetString() << " " << rprimId.GetString() << "\n";
        return new LineSpikeMesh(rprimId);
    }
    void DestroyRprim(HdRprim* rprim) override
    {
        std::cout << "DESTROY rprim " << rprim->GetId().GetString() << "\n";
        delete rprim;
    }

    HdSprim* CreateSprim(const TfToken& typeId, const SdfPath& sprimId) override
    {
        std::cout << "CREATE sprim " << typeId.GetString() << " " << sprimId.GetString() << "\n";
        return new LineSpikeSprim(typeId, sprimId);
    }
    HdSprim* CreateFallbackSprim(const TfToken& typeId) override
    {
        return new LineSpikeSprim(typeId, SdfPath::EmptyPath());
    }
    void DestroySprim(HdSprim* sprim) override
    {
        if (!sprim->GetId().IsEmpty()) {
            std::cout << "DESTROY sprim " << sprim->GetId().GetString() << "\n";
        }
        delete sprim;
    }

    HdBprim* CreateBprim(const TfToken& typeId, const SdfPath& bprimId) override
    {
        std::cout << "CREATE bprim " << typeId.GetString() << " " << bprimId.GetString() << "\n";
        return new LineSpikeRenderSettings(bprimId);
    }
    HdBprim* CreateFallbackBprim(const TfToken& typeId) override
    {
        return new LineSpikeRenderSettings(SdfPath::EmptyPath());
    }
    void DestroyBprim(HdBprim* bprim) override { delete bprim; }

    HdInstancer* CreateInstancer(HdSceneDelegate* delegate, const SdfPath& id) override
    {
        return nullptr;
    }
    void DestroyInstancer(HdInstancer* instancer) override {}

private:
    HdResourceRegistrySharedPtr _resourceRegistry;
};

} // namespace

class LineSpikeRendererPlugin final : public HdRendererPlugin
{
public:
    HdRenderDelegate* CreateRenderDelegate() override { return new LineSpikeRenderDelegate(); }
    HdRenderDelegate* CreateRenderDelegate(const HdRenderSettingsMap& settingsMap) override
    {
        return new LineSpikeRenderDelegate();
    }
    void DeleteRenderDelegate(HdRenderDelegate* renderDelegate) override { delete renderDelegate; }
    bool IsSupported(
        const HdRendererCreateArgs& rendererCreateArgs,
        std::string* reasonWhyNot = nullptr) const override
    {
        return true;
    }
};

// Turns a change to a prim's "line" container into a change to its primvars as well.
class LineSpikeDirtySceneIndex final : public HdSingleInputFilteringSceneIndexBase
{
public:
    static HdSceneIndexBaseRefPtr New(const HdSceneIndexBaseRefPtr& input)
    {
        return TfCreateRefPtr(new LineSpikeDirtySceneIndex(input));
    }

    HdSceneIndexPrim GetPrim(const SdfPath& primPath) const override
    {
        return _GetInputSceneIndex()->GetPrim(primPath);
    }
    SdfPathVector GetChildPrimPaths(const SdfPath& primPath) const override
    {
        return _GetInputSceneIndex()->GetChildPrimPaths(primPath);
    }

protected:
    explicit LineSpikeDirtySceneIndex(const HdSceneIndexBaseRefPtr& input)
        : HdSingleInputFilteringSceneIndexBase(input)
        , _mapDirty(!TfGetenvBool("LINE_SPIKE_NO_DIRTY_MAP", false))
    {
        std::cout << "scene index plugin appended for renderer " << rendererDisplayName
                  << (_mapDirty ? "" : " (dirty mapping off)") << "\n";
    }

    void _PrimsAdded(
        const HdSceneIndexBase& sender, const HdSceneIndexObserver::AddedPrimEntries& entries) override
    {
        _SendPrimsAdded(entries);
    }
    void _PrimsRemoved(
        const HdSceneIndexBase& sender,
        const HdSceneIndexObserver::RemovedPrimEntries& entries) override
    {
        _SendPrimsRemoved(entries);
    }
    void _PrimsDirtied(
        const HdSceneIndexBase& sender,
        const HdSceneIndexObserver::DirtiedPrimEntries& entries) override
    {
        static const HdDataSourceLocator lineLocator(lineToken);
        HdSceneIndexObserver::DirtiedPrimEntries mapped = entries;
        for (HdSceneIndexObserver::DirtiedPrimEntry& entry : mapped) {
            std::cout << "scene index: " << entry.primPath.GetString() << " dirtied at "
                      << entry.dirtyLocators << "\n";
            if (_mapDirty && entry.dirtyLocators.Intersects(lineLocator)) {
                // One locator for each kind of prim that carries line data, since each kind
                // has its own translation from locators to dirty bits.
                entry.dirtyLocators.insert(HdPrimvarsSchema::GetDefaultLocator());
                entry.dirtyLocators.insert(HdMaterialSchema::GetDefaultLocator());
                entry.dirtyLocators.insert(HdRenderSettingsSchema::GetNamespacedSettingsLocator());
            }
        }
        _SendPrimsDirtied(mapped);
    }

private:
    bool _mapDirty;
};

class LineSpikeSceneIndexPlugin final : public HdSceneIndexPlugin
{
protected:
    HdSceneIndexBaseRefPtr _AppendSceneIndex(
        const HdSceneIndexBaseRefPtr& inputScene,
        const HdContainerDataSourceHandle& inputArgs) override
    {
        // Render settings reach their Hydra form through declared dependencies, and nothing
        // upstream forwards those: without this an edit to a setting never dirties the bprim.
        return LineSpikeDirtySceneIndex::New(HdDependencyForwardingSceneIndex::New(inputScene));
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    HdRendererPluginRegistry::Define<LineSpikeRendererPlugin>();
    HdSceneIndexPluginRegistry::Define<LineSpikeSceneIndexPlugin>();
}

TF_REGISTRY_FUNCTION(HdSceneIndexPlugin)
{
    HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
        rendererDisplayName,
        TfToken("LineSpikeSceneIndexPlugin"),
        nullptr,
        0,
        HdSceneIndexPluginRegistry::InsertionOrderAtStart);
}

PXR_NAMESPACE_CLOSE_SCOPE
