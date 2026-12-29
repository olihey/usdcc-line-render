#include "hydra/renderProducts.h"

#include "hydra/renderSettings.h"

#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/imaging/hd/camera.h>
#include <pxr/imaging/hd/renderProductSchema.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/utils.h>

#include <cmath>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PRIVATE_TOKENS(_tokens, ((productType, "npr:productType"))(svg));

namespace {

template <class Source, class T>
T Read(Source const& source, T const& fallback)
{
    return source ? source->GetTypedValue(0.0f) : fallback;
}

bool IsSvg(HdRenderProductSchema product)
{
    // USD's own productType is for what most renderers can make. A renderer's own attribute wins.
    if (HdContainerDataSourceHandle const settings = product.GetNamespacedSettings())
        if (auto const own = HdSampledDataSource::Cast(settings->Get(_tokens->productType)))
            return VtValue::Cast<TfToken>(own->GetValue(0.0f)).GetWithDefault<TfToken>() == _tokens->svg;
    return Read(product.GetType(), TfToken()) == _tokens->svg;
}

// Of the pixels in a row, those whose centers lie between two places, as USD wants it.
void FindPixels(float low, float high, int count, int* first, int* last)
{
    *first = int(std::ceil(double(low) * count - 0.5));
    *last = int(std::ceil(double(high) * count - 0.5)) - 1;
}

// False when there is nothing to draw.
bool FrameProduct(HdRenderProductSchema product, HdCamera const& camera, usdcc_npr::Frame* frame)
{
    GfVec2i size = Read(product.GetResolution(), GfVec2i(0));
    if (size[0] <= 0 || size[1] <= 0)
        size = frame->window.GetSize();
    // From the lower left corner to the upper right one. A framing's rows count from the top.
    const GfVec4f part = Read(product.GetDataWindowNDC(), GfVec4f(0.0f, 0.0f, 1.0f, 1.0f));
    GfVec2i first, last;
    FindPixels(part[0], part[2], size[0], &first[0], &last[0]);
    FindPixels(1.0f - part[3], 1.0f - part[1], size[1], &first[1], &last[1]);
    if (last[0] < first[0] || last[1] < first[1])
        return false;
    const GfRect2i dataWindow(first, last);
    const float pixelAspectRatio = Read(product.GetPixelAspectRatio(), 1.0f);
    const CameraUtilFraming framing(GfRange2f(GfVec2f(0.0f), GfVec2f(float(size[0]), float(size[1]))), dataWindow,
                                    pixelAspectRatio > 0.0f ? pixelAspectRatio : 1.0f);
    const TfToken policy =
        Read(product.GetAspectRatioConformPolicy(), HdAspectRatioConformPolicyTokens->expandAperture);
    frame->view = camera.GetTransform().GetInverse();
    frame->projection =
        framing.ApplyToProjectionMatrix(camera.ComputeProjectionMatrix(), HdUtils::ToConformWindowPolicy(policy));
    frame->width = dataWindow.GetWidth();
    frame->height = dataWindow.GetHeight();
    frame->window = GfRect2i(GfVec2i(0), frame->width, frame->height);
    frame->fullHeight = double(size[1]);
    return true;
}

}  // namespace

std::vector<HdUsdccNprSvgFile> HdUsdccNprFindSvgProducts(HdRenderIndex* index, HdRenderPassState const& passState,
                                                         usdcc_npr::Frame const& pass, std::string* problems)
{
    std::vector<HdUsdccNprSvgFile> files;
    HdRenderSettingsSchema settings = HdUsdccNprFindRenderSettings(*index);
    if (!settings)
        return files;
    HdRenderProductVectorSchema products = settings.GetRenderProducts();
    for (size_t i = 0; products && i < products.GetNumElements(); ++i)
    {
        HdRenderProductSchema product = products.GetElement(i);
        if (!product || !IsSvg(product))
            continue;
        const auto leaveOut = [&](std::string const& reason) {
            *problems += "<" + Read(product.GetPath(), SdfPath()).GetString() + "> is not written: " + reason + "\n";
        };
        HdUsdccNprSvgFile file{Read(product.GetName(), TfToken()).GetString(), pass};
        if (file.path.empty())
        {
            leaveOut("it has no productName");
            continue;
        }
        const SdfPath cameraPath = Read(product.GetCameraPrim(), SdfPath());
        auto const* camera = cameraPath.IsEmpty()
                                 ? passState.GetCamera()
                                 : static_cast<HdCamera const*>(index->GetSprim(HdPrimTypeTokens->camera, cameraPath));
        if (!camera)
            leaveOut("there is no camera <" + cameraPath.GetString() + ">");
        else if (!FrameProduct(product, *camera, &file.frame))
            leaveOut("no pixel is in its data window");
        else
            files.push_back(std::move(file));
    }
    return files;
}

PXR_NAMESPACE_CLOSE_SCOPE
