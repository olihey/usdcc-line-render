// Grey pictures as PNG files. In memory they are linear: 1 is white, 0 reflects nothing.
#pragma once

#include <pxr/imaging/hio/image.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

struct Picture
{
    int width = 0, height = 0;
    std::vector<float> values;

    Picture() = default;
    Picture(int w, int h, float value = 1.0f) : width(w), height(h), values(size_t(w) * size_t(h), value) {}
    float& at(int x, int y) { return values[size_t(y) * size_t(width) + size_t(x)]; }
    float at(int x, int y) const { return values[size_t(y) * size_t(width) + size_t(x)]; }
};

inline float toLinear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
inline float fromLinear(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }

// Whatever is transparent shows a white sheet.
inline bool readPicture(const std::string& path, Picture* picture)
{
    using namespace pxr;
    const HioImageSharedPtr image = HioImage::OpenForReading(path, 0, 0, HioImage::Raw);
    if (!image)
        return false;
    HioImage::StorageSpec storage;
    storage.width = image->GetWidth();
    storage.height = image->GetHeight();
    storage.format = image->GetFormat();
    const HioType type = HioGetHioType(storage.format);
    const int parts = HioGetComponentCount(storage.format);
    if (type != HioTypeUnsignedByte && type != HioTypeUnsignedByteSRGB && type != HioTypeUnsignedShort)
        return false;
    const size_t bytes = type == HioTypeUnsignedShort ? 2 : 1;
    std::vector<unsigned char> data(size_t(storage.width) * size_t(storage.height) * size_t(parts) * bytes);
    storage.data = data.data();
    if (!image->Read(storage))
        return false;
    *picture = Picture(storage.width, storage.height);
    const auto value = [&](size_t i) {
        return bytes == 2 ? float(reinterpret_cast<const unsigned short*>(data.data())[i]) / 65535.0f
                          : float(data[i]) / 255.0f;
    };
    for (size_t p = 0; p < picture->values.size(); ++p)
    {
        const size_t i = p * size_t(parts);
        const float grey = parts < 3 ? toLinear(value(i))
                                     : 0.2126f * toLinear(value(i)) + 0.7152f * toLinear(value(i + 1)) +
                                           0.0722f * toLinear(value(i + 2));
        const float alpha = parts == 4 ? value(i + 3) : parts == 2 ? value(i + 1) : 1.0f;
        picture->values[p] = grey * alpha + 1.0f - alpha;
    }
    return true;
}

inline bool writePicture(const std::string& path, const Picture& picture)
{
    using namespace pxr;
    std::vector<unsigned char> data;
    for (const float value : picture.values)
        data.insert(data.end(), 3, (unsigned char)std::lround(255.0f * fromLinear(std::clamp(value, 0.0f, 1.0f))));
    HioImage::StorageSpec storage;
    storage.width = picture.width;
    storage.height = picture.height;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = data.data();
    const HioImageSharedPtr image = HioImage::OpenForWriting(path);
    return image && image->Write(storage);
}
