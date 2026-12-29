// Where the strokes are that smoke carries along. They are the only thing in the renderer that one frame has from
// another: a frame goes on from the places of the one before it, or reads its own from a file.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/usd/sdf/path.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace usdcc_npr {

// A place in the smoke with a stroke on it.
struct StrokePlace
{
    pxr::GfVec3f at = pxr::GfVec3f(0.0f);    // in the space of the volume's object
    pxr::GfVec2f way = pxr::GfVec2f(0.0f);   // along which its stroke went the last time. 0 if it had none yet
    uint32_t id = 0;                         // the same for as long as it is there: its brush, among other things
    int32_t tone = -1;                       // of its stroke the last time. -1 if it had none yet

    bool operator==(const StrokePlace& other) const
    {
        return at == other.at && way == other.way && id == other.id && tone == other.tone;
    }
};

using StrokePlaces = std::vector<StrokePlace>;

// The places that each volume's frames began with. Only for the thread that draws.
class PlaceBook
{
public:
    // A volume, and the number of one of its instances.
    using Key = std::pair<pxr::SdfPath, int>;

    enum class Start
    {
        kAnew,     // no frame is known that this one could go on from
        kFollows,  // from the frame before it
        kStored,   // as it began when it was drawn before, or as the file has it
    };

    struct Opened
    {
        Start start = Start::kAnew;
        StrokePlaces places;
    };

    // What a frame begins with. One that is drawn again begins with the same, so it gives the same picture. The one
    // after the last that was drawn goes on from that. Any other is looked up, and if nothing knows it, one that is
    // less than a second after the last goes on from that too. `file` may be empty, or not be there yet.
    Opened open(const Key& key, std::optional<double> time, double framesPerSecond, const std::string& file);

    // What it ends with, and how far each place goes until the next frame. If it `writes`, what it began with goes to
    // the file unless that has it. False with a `problem` if it cannot.
    bool close(const Key& key, std::optional<double> time, const std::string& file, bool writes, Opened&& began,
               StrokePlaces&& places, std::vector<pxr::GfVec3f>&& steps, std::string* problem);

private:
    // Frames are counted in thousandths, so that rounding does not make two of one.
    using Moment = int64_t;
    static Moment _momentOf(double time);

    struct Track
    {
        std::optional<Moment> moment;  // of the frame that was drawn last
        Opened began;
        StrokePlaces places;
        std::vector<pxr::GfVec3f> steps;
        std::map<Moment, StrokePlaces> known;  // what other frames began with
    };

    using RecordKey = std::tuple<std::string, int, Moment>;
    struct File
    {
        int64_t size = 0;  // of the part that has been read
        std::map<RecordKey, StrokePlaces> records;
    };

    // Reads what has come to a file since the last time.
    File& _read(const std::string& path);
    static StrokePlaces _carried(const Track& track, double frames);

    std::map<Key, Track> _tracks;
    std::map<std::string, File> _files;
};

}  // namespace usdcc_npr
