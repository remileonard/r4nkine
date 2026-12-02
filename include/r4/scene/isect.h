// r4/scene/isect.h - the ISECT traversal: the hits of segments with the triangles of the graph (picking, shots, lines of sight,
// ground height). The renderer keeps a copy of the triangles of each mesh it uploads (GpuMesh::triangles); the queries use it, on
// the CPU, with a bounding volume hierarchy made at the first query of each mesh.
#pragma once

#include "r4/math.h"
#include "r4/scene/node.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace r4::assets {
struct Mesh;
}

namespace r4::scene {

// the triangles of a mesh on the CPU: 3 indices for each triangle
class TriangleSet {
public:
    TriangleSet(std::vector<Vec3> positions, std::vector<uint32_t> indices);
    // null for a mesh of lines or points, or without triangles
    static std::shared_ptr<TriangleSet> fromMesh(const assets::Mesh &mesh);

    size_t triangleCount() const {
        return indices_.size() / 3;
    }
    const std::vector<Vec3> &positions() const {
        return positions_;
    }
    const std::vector<uint32_t> &indices() const {
        return indices_;
    }
    // the normal of a triangle by its winding (counterclockwise in front), unit length
    Vec3 normal(uint32_t triangle) const;

    // the hit of the point o + t * d, t in [0, tMax]; d does not need to be a unit vector. side: 0 both faces, 1 the front faces
    // only (the segment comes from their counterclockwise side), -1 the back faces only.
    // nearest: the smallest t; false for none
    bool nearest(Vec3 o, Vec3 d, float tMax, float &t, uint32_t &triangle, int side = 0) const;
    // all the hits, in no order
    struct RawHit {
        float t;
        uint32_t triangle;
    };
    void all(Vec3 o, Vec3 d, float tMax, std::vector<RawHit> &out, int side = 0) const;

private:
    struct BvhNode {
        Box box;
        uint32_t first = 0; // a leaf: its first triangle in order_; else its left child (the right child follows the left subtree)
        uint32_t count = 0; // 0 for an inner node
        uint32_t right = 0;
    };
    std::vector<Vec3> positions_;
    std::vector<uint32_t> indices_;
    mutable std::once_flag built_;
    mutable std::vector<BvhNode> nodes_;
    mutable std::vector<uint32_t> order_;
    void build() const;
    uint32_t buildNode(uint32_t first, uint32_t count, const std::vector<Vec3> &centers) const;
    template <class OnHit> void traverse(Vec3 o, Vec3 d, float &tMax, int side, OnHit &&onHit) const;
};

// from start to end
struct Segment {
    Vec3 start;
    Vec3 end;
};
// from origin along direction (made a unit vector), up to length
inline Segment ray(Vec3 origin, Vec3 direction, float length) {
    return {origin, origin + normalize(direction) * length};
}

struct Hit {
    Vec3 point;           // in the space of the root of the query
    Vec3 normal;          // of the face, in the space of the root, unit length, turned to the start of the segment
    bool front = true;    // the segment came from the front of the face (its counterclockwise side)
    float distance = 0;   // from the start of the segment, in the space of the root
    Node *node = nullptr; // the Geode or the Instancer that holds the triangle
    Mat4 matrix;          // from the space of the mesh to the space of the root
    int drawable = -1;    // its index in the Geode, or the index of the part of the Instancer
    int instance = -1;    // for an Instancer: the index of the instance (instances first, then placements)
    uint32_t triangle = 0;
};

// ALL: the faces from both sides (the ground and the walls of a walk). SHOWN: the faces that the renderer draws: the back of a face
// is skipped when its material is not doubleSided (a click on what the user sees: not the near side of a sky dome seen from out).
enum class Faces {
    ALL,
    SHOWN
};

// The ISECT traversal from root (its matrix is used: the results are in the space of its parent) with the meshes that have
// triangles. It skips a node and its children when (isectMask & mask) == 0. A Switch: its active children. A LOD: its first child
// (the most detailed), whatever the eye. An Instancer: its first level. A Billboard and its children: skipped (they turn to an
// eye, and a query has none). The bounds of the nodes skip the parts of the graph that the segment does not cross.
// The nearest hit; false for none.
bool intersect(Node &root, const Segment &segment, Hit &hit, uint32_t mask = 0xffffffffu, Faces faces = Faces::ALL);
// all the hits, from the nearest; the hits of the two triangles of an edge are one hit
std::vector<Hit> intersectAll(Node &root, const Segment &segment, uint32_t mask = 0xffffffffu, Faces faces = Faces::ALL);

} // namespace r4::scene
