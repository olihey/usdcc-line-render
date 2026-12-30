// A small simulation of smoke that rises and rolls, so that there is a sequence with real eddies to draw.
#pragma once

#include "core/volume.h"

#include <vector>

// Stable fluids on a staggered grid (Stam 1999), with MacCormack steps (Selle et al. 2008) and vorticity confinement
// (Fedkiw et al. 2001). A length of 1 is a voxel and a time of 1 is a frame. The same on every run.
class Plume
{
public:
    struct Kind
    {
        float lift = 0.25f;    // how much faster hot smoke gets in a frame
        float swirl = 0.05f;   // how much of the small eddies is given back
        float hole = 0.055f;   // how wide the hole is that it comes from, as a part of the height
        float cooler = 0.985f, thinner = 0.985f;  // what is left after a frame
    };
    Plume(int nx, int ny, int nz, const Kind& kind);

    void step();  // one frame
    // The smoke as it is, in a box that is 2 high.
    usdcc_npr::Volume volume() const;
    static pxr::GfMatrix4d placed(const int* size);  // where a box of so many voxels is
    // How far smoke moves in a frame, on average, and at most.
    double meanSpeed() const, topSpeed() const;

private:
    // Numbers on a grid whose first one is at an offset from the corner of the box.
    struct Grid
    {
        int size[3];
        float offset[3];
        std::vector<float> values;

        size_t index(int x, int y, int z) const { return (size_t(z) * size_t(size[1]) + size_t(y)) * size_t(size[0]) + size_t(x); }
        float sample(float x, float y, float z, float* low = nullptr, float* high = nullptr) const;
    };
    Grid _make(int x, int y, int z, float ox, float oy, float oz) const;
    void _wayAt(float x, float y, float z, float* way) const;
    void _carry(Grid* grid, float dt) const;
    void _force(float dt);
    void _project();

    int _n[3];
    Kind _kind;
    Grid _u, _v, _w, _density, _heat;
    std::vector<float> _pressure;
    double _time = 0.0;
};
