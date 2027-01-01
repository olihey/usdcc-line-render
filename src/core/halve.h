// Pictures that get smaller and smaller, for what is seen from farther away.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace usdcc_npr {

// The same picture with half as many values each way, or one more if they are odd. `Sum` is what values are added up in.
template <class Sum, class Value>
std::vector<Value> halve(const std::vector<Value>& values, int width, int height, int newWidth, int newHeight)
{
    // The ways are looked at one after the other. A new value covers the same part of the way as the old ones it is
    // made of, also where these do not go up evenly.
    const auto along = [](const std::vector<Value>& from, int count, int newCount, int lines, bool isRow) {
        std::vector<Value> to(size_t(newCount) * size_t(lines));
        const double scale = double(count) / newCount;
        const auto index = [&](int line, int i, int length) {
            return isRow ? size_t(line) * size_t(length) + size_t(i) : size_t(i) * size_t(lines) + size_t(line);
        };
        for (int i = 0; i < newCount; ++i)
        {
            const double low = i * scale, high = (i + 1) * scale;
            const int first = int(std::floor(low)), last = std::min(int(std::ceil(high)), count);
            for (int line = 0; line < lines; ++line)
            {
                Sum sum(0.0);
                for (int k = first; k < last; ++k)
                    sum += Sum(from[index(line, k, count)]) * (std::min(high, k + 1.0) - std::max(low, double(k)));
                to[index(line, i, newCount)] = Value(sum / scale);
            }
        }
        return to;
    };
    return along(along(values, width, newWidth, height, true), height, newHeight, newWidth, false);
}

}  // namespace usdcc_npr
