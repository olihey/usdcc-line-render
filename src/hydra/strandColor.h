// The color that a material gives each strand of hair: a small program of the nodes between what the curves have for
// each strand, as a random number, and the color of the surface.
#pragma once

#include "hydra/texture.h"

#include "core/colorMap.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/token.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprStrandColor
{
public:
    ~HdUsdccNprStrandColor();

    // That of a surface, or null if it can't be told, as it has a node that is not known here.
    static std::shared_ptr<const HdUsdccNprStrandColor> Read(HdMaterialNetworkSchema const& network,
                                                             HdMaterialNodeSchema const& surface);

    // The color if it is the same everywhere.
    std::optional<GfVec3f> Single() const;
    // What it asks the curves for.
    std::vector<TfToken> const& Primvars() const { return _primvars; }
    // The same for those that say the same.
    std::string const& Key() const { return _key; }

    // Reads its textures, once. False, with a warning, if one can't be read. Before At().
    bool Load() const;
    // The color, linear and not below 0, from a value for each of the primvars, or null for one that there is none of. A
    // single number is in all four places. `scratch` is only there to be used again.
    GfVec3f At(std::vector<GfVec4f const*> const& values, std::vector<GfVec4f>* scratch) const;

private:
    class Builder;
    struct Node;

    HdUsdccNprStrandColor();

    std::vector<Node> _nodes;  // each after those that it uses. The last one is the color
    std::vector<TfToken> _primvars;
    std::vector<HdUsdccNprColorTexture> _textures;
    mutable std::mutex _mutex;  // for the one below
    mutable std::vector<std::shared_ptr<const usdcc_npr::ColorMap>> _maps;  // of the textures, when they have been read
    std::string _key;
};

PXR_NAMESPACE_CLOSE_SCOPE
