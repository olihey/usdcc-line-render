#include "core/style.h"

#include <algorithm>
#include <tuple>
#include <utility>

using namespace pxr;

namespace ulr {

namespace {

// What a hidden line looks like unless something asks for another look.
constexpr float kHiddenWidth = 0.5f;  // of the settings' line
const std::vector<float> kHiddenDashes = {6.0f, 4.0f};

}  // namespace

const char* lineTypeName(LineType type)
{
    switch (type)
    {
    case kLineIntersection: return "intersection";
    case kLineCrease: return "crease";
    case kLineBorder: return "border";
    case kLineAuthored: return "authored";
    case kLineOutline: return "outline";
    case kLineTypeCount: break;
    }
    return "";
}

void StyleEdits::apply(LineStyle* style) const
{
    if (show)
        style->show = *show;
    if (width)
        style->width = *width;
    if (color)
        style->color = *color;
    if (opacity)
        style->opacity = *opacity;
    if (dashes)
        style->dashes = *dashes;
}

StyleBinding StyleBinding::over(const StyleBinding& above) const
{
    const auto choose = [](const SdfPath& own, const SdfPath& other) { return own.IsEmpty() ? other : own; };
    StyleBinding result;
    result.all = choose(all, above.all);
    result.hidden = choose(hidden, above.hidden);
    for (size_t t = 0; t < types.size(); ++t)
        result.types[t] = choose(types[t], above.types[t]);
    return result;
}

bool StyleBinding::operator<(const StyleBinding& other) const
{
    const SdfPath::FastLessThan less;
    if (all != other.all)
        return less(all, other.all);
    if (hidden != other.hidden)
        return less(hidden, other.hidden);
    return std::lexicographical_compare(types.begin(), types.end(), other.types.begin(), other.types.end(), less);
}

StyleTable::StyleTable(const StyleSettings& settings, Find find)
    : _settings(settings), _find(std::move(find))
{
}

int StyleTable::add(const StyleBinding& binding)
{
    const auto [known, isNew] = _known.emplace(binding, int(_styles.size()));
    if (!isNew)
        return known->second;

    const auto edits = [&](const SdfPath& path) { return path.IsEmpty() ? nullptr : _find(path); };
    const StyleEdits* const all = edits(binding.all);
    const StyleEdits* const hiddenEdits = edits(binding.hidden);
    _styles.resize(_styles.size() + 2 * kLineTypeCount);
    for (int t = 0; t < kLineTypeCount; ++t)
    {
        LineStyle visible = _settings.line;
        _settings.types[size_t(t)].apply(&visible);
        if (all)
            all->apply(&visible);
        if (const StyleEdits* const own = edits(binding.types[size_t(t)]))
            own->apply(&visible);

        LineStyle hidden = visible;
        hidden.width = kHiddenWidth * _settings.line.width;
        hidden.dashes = kHiddenDashes;
        _settings.hidden.apply(&hidden);
        // A prim that names a style for its hidden lines wants to see them.
        hidden.show = hiddenEdits ? true : _settings.hidden.show.value_or(false);
        if (hiddenEdits)
            hiddenEdits->apply(&hidden);
        // Nothing shows the hidden lines of a type whose visible ones are not wanted.
        hidden.show = hidden.show && visible.show;

        _styles[size_t(known->second + index(LineType(t), false))] = std::move(visible);
        _styles[size_t(known->second + index(LineType(t), true))] = std::move(hidden);
    }
    return known->second;
}

std::vector<StyleLayer> StyleTable::layers() const
{
    std::vector<int> order;
    for (size_t i = 0; i < _styles.size(); ++i)
        if (draws(int(i)))
            order.push_back(int(i));
    const auto look = [&](int i) {
        const LineStyle& s = _styles[size_t(i)];
        return std::make_tuple(s.color[0], s.color[1], s.color[2], s.opacity);
    };
    std::stable_sort(order.begin(), order.end(), [&](int x, int y) {
        const int orderX = drawOrder(x), orderY = drawOrder(y);
        return orderX != orderY ? orderX < orderY : look(x) < look(y);
    });
    std::vector<StyleLayer> layers;
    for (size_t i = 0; i < order.size(); ++i)
    {
        const LineStyle& style = _styles[size_t(order[i])];
        if (i == 0 || look(order[i]) != look(order[i - 1]))
            layers.push_back({style.color, std::min(style.opacity, 1.0f), {}});
        layers.back().styles.push_back(order[i]);
    }
    return layers;
}

}  // namespace ulr
