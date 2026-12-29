#include "core/places.h"

#include <pxr/base/arch/fileSystem.h>
#include <pxr/base/tf/fileUtils.h>
#include <pxr/base/tf/stringUtils.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <type_traits>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// A file is a row of records, one for each volume and frame, and the last of several for the same one counts. Each is
//   8 bytes   kMark
//   uint32    how many bytes follow
//   int64     the frame, in thousandths
//   int32     the instance
//   uint32    how long the volume's path is, and the path
//   uint32    how many places there are, and those as StrokePlace has them
// all with the lowest byte first, as every machine has them that OpenUSD runs on.
constexpr char kMark[8] = {'n', 'p', 'r', 'P', 'l', 'a', 'c', '1'};
constexpr size_t kLeastBody = 8 + 4 + 4 + 4;
constexpr size_t kMostBody = size_t(1) << 28;
static_assert(std::is_trivially_copyable_v<StrokePlace> && sizeof(StrokePlace) == 28);

// Frames of one volume that are remembered: about 50 kilobytes each.
constexpr size_t kMostKnown = 1000;

template <class T>
void put(std::string* out, const T& value)
{
    out->append(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <class T>
T take(const char*& from)
{
    T value;
    std::memcpy(&value, from, sizeof(T));
    from += sizeof(T);
    return value;
}

}  // namespace

PlaceBook::Moment PlaceBook::_momentOf(double time)
{
    return Moment(std::llround(time * 1000.0));
}

StrokePlaces PlaceBook::_carried(const Track& track, double frames)
{
    StrokePlaces places = track.places;
    for (size_t i = 0; i < places.size() && i < track.steps.size(); ++i)
        places[i].at += track.steps[i] * float(frames);
    return places;
}

PlaceBook::Opened PlaceBook::open(const Key& key, std::optional<double> time, double framesPerSecond,
                                  const std::string& file)
{
    if (!time)
        return {};
    const Moment moment = _momentOf(*time);
    Track& track = _tracks[key];
    const Moment gone = track.moment ? moment - *track.moment : -1;
    if (gone == 0 && track.began.start != Start::kAnew)
        return track.began;
    if (gone == 1000)
        return {Start::kFollows, _carried(track, 1.0)};
    if (const auto known = track.known.find(moment); known != track.known.end())
        return {Start::kStored, known->second};
    if (!file.empty())
    {
        const File& stored = _read(file);
        const auto record = stored.records.find({key.first.GetString(), key.second, moment});
        if (record != stored.records.end())
            return {Start::kStored, record->second};
    }
    if (gone > 0 && double(gone) <= 1000.0 * framesPerSecond)
        return {Start::kFollows, _carried(track, double(gone) / 1000.0)};
    return {};
}

bool PlaceBook::close(const Key& key, std::optional<double> time, const std::string& file, bool writes, Opened&& began,
                      StrokePlaces&& places, std::vector<GfVec3f>&& steps, std::string* problem)
{
    if (!time)
        return true;
    const Moment moment = _momentOf(*time);
    Track& track = _tracks[key];
    track.moment = moment;
    track.began = std::move(began);
    track.places = std::move(places);
    track.steps = std::move(steps);
    // One that began anew is not worth remembering: the frame before it may be drawn yet.
    if (track.began.start == Start::kAnew)
        return true;
    track.known[moment] = track.began.places;
    if (track.known.size() > kMostKnown)
    {
        // The one that is farthest away.
        const auto first = track.known.begin(), last = std::prev(track.known.end());
        track.known.erase(moment - first->first > last->first - moment ? first : last);
    }
    if (!writes || file.empty())
        return true;

    File& stored = _read(file);
    const RecordKey name(key.first.GetString(), key.second, moment);
    const auto record = stored.records.find(name);
    if (record != stored.records.end() && record->second == track.began.places)
        return true;
    std::string body;
    put(&body, int64_t(moment));
    put(&body, int32_t(key.second));
    put(&body, uint32_t(key.first.GetString().size()));
    body += key.first.GetString();
    put(&body, uint32_t(track.began.places.size()));
    body.append(reinterpret_cast<const char*>(track.began.places.data()),
                track.began.places.size() * sizeof(StrokePlace));
    std::string text(kMark, sizeof(kMark));
    put(&text, uint32_t(body.size()));
    text += body;

    if (const std::string folder = TfGetPathName(file); !folder.empty())
        TfMakeDirs(folder, -1, true);
    FILE* const out = ArchOpenFile(file.c_str(), "ab");
    // In one piece, so that another process may write to the same file.
    const bool isWritten = out && std::fwrite(text.data(), 1, text.size(), out) == text.size();
    const bool isClosed = out && std::fclose(out) == 0;
    if (!isWritten || !isClosed)
    {
        *problem = "can't write the places of strokes to '" + file + "'";
        return false;
    }
    return true;
}

PlaceBook::File& PlaceBook::_read(const std::string& path)
{
    File& known = _files[path];
    FILE* const in = ArchOpenFile(path.c_str(), "rb");
    if (!in)
    {
        known = {};
        return known;
    }
    const int64_t size = ArchGetFileLength(in);
    // A shorter one is another file.
    if (size < known.size)
        known = {};
    std::string text(size_t(std::max<int64_t>(size - known.size, 0)), '\0');
    if (!text.empty())
        text.resize(size_t(std::max<int64_t>(ArchPRead(in, text.data(), text.size(), known.size), 0)));
    std::fclose(in);

    size_t start = 0;
    while ((start = text.find(kMark, start, sizeof(kMark))) != std::string::npos)
    {
        const char* from = text.data() + start + sizeof(kMark);
        const size_t left = text.size() - start - sizeof(kMark);
        if (left < 4)
            break;
        const size_t length = take<uint32_t>(from);
        if (length < kLeastBody || length > kMostBody)
        {
            start += sizeof(kMark);  // no record of ours: look on
            continue;
        }
        // Someone is still writing it.
        if (left - 4 < length)
            break;
        const char* const end = from + length;
        const Moment moment = take<int64_t>(from);
        const int instance = take<int32_t>(from);
        const size_t letters = take<uint32_t>(from);
        if (letters <= length - kLeastBody)
        {
            std::string name(from, letters);
            from += letters;
            const size_t count = take<uint32_t>(from);
            if (size_t(end - from) == count * sizeof(StrokePlace))
            {
                StrokePlaces places(count);
                if (count > 0)
                    std::memcpy(static_cast<void*>(places.data()), from, count * sizeof(StrokePlace));
                bool isWhole = true;
                for (const StrokePlace& place : places)
                    for (const float number : {place.at[0], place.at[1], place.at[2], place.way[0], place.way[1]})
                        isWhole = isWhole && std::isfinite(number);
                if (isWhole)
                    known.records[{std::move(name), instance, moment}] = std::move(places);
            }
        }
        start += sizeof(kMark) + 4 + length;
    }
    // From where a record may still be missing its end.
    known.size += int64_t(start == std::string::npos ? text.size() : start);
    return known;
}

}  // namespace usdcc_npr
