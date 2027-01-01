// A small animal with fur, as a stage would hold it: skins with a direction and a length of fur at each point, and the
// strands of a groom. See README.md.
#pragma once

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3i.h>

#include <string>
#include <vector>

// A closed surface that fur grows on, or that is bare. Points are in the world.
struct Skin
{
    std::string name;
    std::vector<pxr::GfVec3f> points, normals;
    std::vector<pxr::GfVec3i> triangles;
    // Along the surface and one long, the way the fur is combed, and how long it is there. Empty on a bare skin, and
    // on one of a stage that says nothing about fur.
    std::vector<pxr::GfVec3f> direction;
    std::vector<float> length;
    float lift = 0.35f;  // how much a hair stands off the surface where it starts: 0 lies flat, 1 stands straight

    bool hasFur() const { return !direction.empty(); }
};

// Strands as `BasisCurves` hold them: points one strand after the other, and a width at each.
struct GroomStrands
{
    std::vector<int> counts;
    std::vector<pxr::GfVec3f> points;
    std::vector<float> widths;
};

struct Groom
{
    std::vector<Skin> skins;
    GroomStrands strands;
};

// The animal: a body, a head with a snout and ears, and a tail with long fur, and bare eyes and a nose. Its fur has
// `count` strands, which stick together in wisps.
Groom makeAnimal(int count, int seed);

// As meshes with the primvars `furDirection`, `furLength` and `furLift`, and one `BasisCurves` prim.
bool writeGroom(const std::string& path, const Groom& groom);

// All meshes and curves of a stage, where they are in the world at its first time. A mesh without `furDirection` is
// bare. `report` says what was found, or what went wrong.
bool readGroom(const std::string& path, Groom* groom, std::string* report);
