#include "core/smudge.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr int kValues = 5;
// Less dust than this hides nothing that shows, and is mostly what is left of sums.
constexpr double kLeast = 1e-5;

// Spreads each pixel evenly over those beside it in its row, as wide as it says. The rows become columns, so the
// next pass goes along the others. Of the values, the last one over the one before is the width.
void spreadRows(const Dust& from, Dust* to)
{
    WorkParallelForN(size_t(from.height), [&](size_t begin, size_t end) {
        // What begins at a pixel less what ends there, so a wide spread costs no more than a narrow one.
        std::vector<double> change(size_t(from.width + 1) * kValues);
        for (size_t y = begin; y < end; ++y)
        {
            std::fill(change.begin(), change.end(), 0.0);
            bool isEmpty = true;
            const auto add = [&](int first, int last, const float* values, double part) {
                first = std::max(first, 0);
                last = std::min(last, from.width - 1);
                if (first > last || !(part > 0.0))
                    return;
                for (int i = 0; i < kValues; ++i)
                {
                    change[size_t(first) * kValues + size_t(i)] += part * double(values[i]);
                    change[size_t(last + 1) * kValues + size_t(i)] -= part * double(values[i]);
                }
            };
            for (int x = 0; x < from.width; ++x)
            {
                const float* const values = from.at(x, int(y));
                if (!(values[3] > 0.0f))
                    continue;
                isEmpty = false;
                const double reach = std::max(double(values[4]) / double(values[3]), 0.0), whole = std::floor(reach);
                const int n = int(whole);
                const double share = 1.0 / (2.0 * reach + 1.0), part = reach - whole;
                add(x - n, x + n, values, share * (1.0 - part));
                add(x - n - 1, x + n + 1, values, share * part);
            }
            if (isEmpty)
                continue;
            double sum[kValues] = {};
            for (int x = 0; x < from.width; ++x)
            {
                for (int i = 0; i < kValues; ++i)
                    sum[i] += change[size_t(x) * kValues + size_t(i)];
                if (sum[3] < kLeast)
                    continue;
                float* const values = to->at(int(y), x);
                for (int i = 0; i < kValues; ++i)
                    values[i] = float(std::max(sum[i], 0.0));
            }
        }
    });
}

}  // namespace

void spread(Dust* dust)
{
    // Three even spreads on top of each other are close to a round one.
    for (int pass = 0; pass < 3; ++pass)
    {
        Dust turned(dust->height, dust->width);
        spreadRows(*dust, &turned);
        std::fill(dust->values.begin(), dust->values.end(), 0.0f);
        spreadRows(turned, dust);
    }
}

}  // namespace usdcc_npr
