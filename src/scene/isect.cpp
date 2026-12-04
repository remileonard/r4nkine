// src/scene/isect.cpp - the ISECT traversal: segments against the triangles of the graph, a BVH for each mesh.
#include "r4/scene/isect.h"

#include "r4/assets/model.h"
#include "r4/render/renderer.h"

#include <algorithm>
#include <cmath>

namespace r4::scene {

namespace {

constexpr uint32_t kLeafSize = 4;

// the part [t0, t1] of [0, tMax] in the box; false for none. invD: 1 / d, infinite on an axis where d is 0
bool crossesBox(const Box &b, Vec3 o, Vec3 invD, float tMax) {
    float t0 = 0;
    float t1 = tMax;
    for (int a = 0; a < 3; a++) {
        if (std::isinf(invD[a])) {
            if (o[a] < b.min[a] || o[a] > b.max[a]) {
                return false;
            }
            continue;
        }
        float ta = (b.min[a] - o[a]) * invD[a];
        float tb = (b.max[a] - o[a]) * invD[a];
        if (ta > tb) {
            std::swap(ta, tb);
        }
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) {
            return false;
        }
    }
    return true;
}

// the segment o + t * d, t in [0, tMax], comes into the sphere
bool crossesSphere(const Sphere &s, Vec3 o, Vec3 d, float tMax) {
    if (s.empty()) {
        return false;
    }
    float dd = dot(d, d);
    float t = dd > 0 ? std::clamp(dot(s.center - o, d) / dd, 0.0f, tMax) : 0.0f;
    Vec3 p = o + d * t - s.center;
    return dot(p, p) <= s.radius * s.radius;
}

// Möller and Trumbore; det > 0: the segment comes from the front (counterclockwise) side. side: 0 both, 1 front, -1 back
bool hitTriangle(Vec3 a, Vec3 b, Vec3 c, Vec3 o, Vec3 d, float tMax, int side, float &t) {
    Vec3 e1 = b - a;
    Vec3 e2 = c - a;
    Vec3 p = cross(d, e2);
    float det = dot(e1, p);
    if (det == 0 || (side > 0 && det < 0) || (side < 0 && det > 0)) {
        return false;
    }
    float inv = 1.0f / det;
    Vec3 s = o - a;
    float u = dot(s, p) * inv;
    if (u < 0 || u > 1) {
        return false;
    }
    Vec3 q = cross(s, e1);
    float v = dot(d, q) * inv;
    if (v < 0 || u + v > 1) {
        return false;
    }
    t = dot(e2, q) * inv;
    return t >= 0 && t <= tMax;
}

} // namespace

// ---- TriangleSet ----

TriangleSet::TriangleSet(std::vector<Vec3> positions, std::vector<uint32_t> indices) : positions_(std::move(positions)), indices_(std::move(indices)) {
    indices_.resize(indices_.size() / 3 * 3);
    // an index out of the positions makes the triangle a point at the first vertex, which nothing hits
    for (uint32_t &i : indices_) {
        if (i >= positions_.size()) {
            i = 0;
        }
    }
}

std::shared_ptr<TriangleSet> TriangleSet::fromMesh(const assets::Mesh &mesh) {
    if (mesh.primitive != assets::Primitive::TRIANGLES || mesh.indices.size() < 3 || mesh.vertices.empty()) {
        return nullptr;
    }
    std::vector<Vec3> p;
    p.reserve(mesh.vertices.size());
    for (const assets::Vertex &v : mesh.vertices) {
        p.push_back(v.position);
    }
    return std::make_shared<TriangleSet>(std::move(p), mesh.indices);
}

Vec3 TriangleSet::normal(uint32_t triangle) const {
    const uint32_t *i = &indices_[triangle * 3];
    Vec3 a = positions_[i[0]];
    return normalize(cross(positions_[i[1]] - a, positions_[i[2]] - a));
}

void TriangleSet::build() const {
    const uint32_t n = (uint32_t)triangleCount();
    std::vector<Vec3> centers(n);
    order_.resize(n);
    for (uint32_t t = 0; t < n; t++) {
        const uint32_t *i = &indices_[t * 3];
        centers[t] = (positions_[i[0]] + positions_[i[1]] + positions_[i[2]]) * (1.0f / 3.0f);
        order_[t] = t;
    }
    nodes_.reserve(n > 0 ? 2 * (n / kLeafSize + 1) : 0);
    if (n > 0) {
        buildNode(0, n, centers);
    }
}

uint32_t TriangleSet::buildNode(uint32_t first, uint32_t count, const std::vector<Vec3> &centers) const {
    const uint32_t index = (uint32_t)nodes_.size();
    nodes_.emplace_back();
    Box box;
    Box middle;
    for (uint32_t k = first; k < first + count; k++) {
        const uint32_t *i = &indices_[order_[k] * 3];
        box.extend(positions_[i[0]]);
        box.extend(positions_[i[1]]);
        box.extend(positions_[i[2]]);
        middle.extend(centers[order_[k]]);
    }
    nodes_[index].box = box;
    Vec3 size = middle.max - middle.min;
    int axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
    if (count <= kLeafSize || size[axis] <= 0) {
        nodes_[index].first = first;
        nodes_[index].count = count;
        return index;
    }
    const uint32_t half = count / 2;
    std::nth_element(order_.begin() + first, order_.begin() + first + half, order_.begin() + first + count, [&](uint32_t a, uint32_t b) {
        return centers[a][axis] < centers[b][axis];
    });
    nodes_[index].first = buildNode(first, half, centers);
    nodes_[index].right = buildNode(first + half, count - half, centers);
    return index;
}

template <class OnHit> void TriangleSet::traverse(Vec3 o, Vec3 d, float &tMax, int side, OnHit &&onHit) const {
    std::call_once(built_, [this]() {
        build();
    });
    if (nodes_.empty()) {
        return;
    }
    const Vec3 invD(1.0f / d.x, 1.0f / d.y, 1.0f / d.z);
    uint32_t stack[64];
    int top = 0;
    stack[top++] = 0;
    while (top > 0) {
        const BvhNode &node = nodes_[stack[--top]];
        if (!crossesBox(node.box, o, invD, tMax)) {
            continue;
        }
        if (node.count > 0) {
            for (uint32_t k = node.first; k < node.first + node.count; k++) {
                const uint32_t tri = order_[k];
                const uint32_t *i = &indices_[tri * 3];
                float t;
                if (hitTriangle(positions_[i[0]], positions_[i[1]], positions_[i[2]], o, d, tMax, side, t)) {
                    onHit(t, tri, tMax);
                }
            }
        } else if (top + 2 <= 64) {
            stack[top++] = node.right;
            stack[top++] = node.first;
        }
    }
}

bool TriangleSet::nearest(Vec3 o, Vec3 d, float tMax, float &t, uint32_t &triangle, int side) const {
    bool found = false;
    traverse(o, d, tMax, side, [&](float th, uint32_t tri, float &limit) {
        found = true;
        t = th;
        triangle = tri;
        limit = th;
    });
    return found;
}

void TriangleSet::all(Vec3 o, Vec3 d, float tMax, std::vector<RawHit> &out, int side) const {
    traverse(o, d, tMax, side, [&](float th, uint32_t tri, float &) {
        out.push_back({th, tri});
    });
}

// ---- the traversal ----

namespace {

struct Query {
    Vec3 o; // in the space of the parent of the root
    Vec3 d;
    uint32_t mask = 0xffffffffu;
    Faces faces = Faces::ALL;
    bool all = false;
    float best = 1; // the nearest t found, for the nearest hit
    Hit hit;
    bool found = false;
    std::vector<Hit> hits;
    float limit() const {
        return all ? 1.0f : best;
    }
};

Hit makeHit(const Query &q, float t, const TriangleSet &tris, uint32_t triangle, Node &node, const Mat4 &world, int drawable, int instance) {
    Hit h;
    h.point = q.o + q.d * t;
    h.distance = t * length(q.d);
    Vec3 n = normalize(transformVector(normalMatrix(world), tris.normal(triangle)));
    h.front = dot(n, q.d) <= 0;
    h.normal = h.front ? n : -n;
    h.node = &node;
    h.matrix = world;
    h.drawable = drawable;
    h.instance = instance;
    h.triangle = triangle;
    return h;
}

// the triangles of a mesh at world, with its material (null: both faces)
void testMesh(Query &q, const render::GpuMesh *mesh, const render::MaterialInstance *material, const Mat4 &world, Node &node, int drawable, int instance) {
    if (!mesh || !mesh->triangles || !crossesSphere(mesh->bounds.transformed(world), q.o, q.d, q.limit())) {
        return;
    }
    // SHOWN: the front faces of a one-sided material; a mirror (a negative determinant) turns the faces
    int side = 0;
    if (q.faces == Faces::SHOWN && material && !material->params.doubleSided) {
        side = glm::determinant(glm::mat3(world)) < 0 ? -1 : 1;
    }
    const TriangleSet &tris = *mesh->triangles;
    const Mat4 inv = inverse(world);
    const Vec3 lo = transformPoint(inv, q.o);
    const Vec3 ld = transformVector(inv, q.d);
    if (q.all) {
        std::vector<TriangleSet::RawHit> raw;
        tris.all(lo, ld, 1.0f, raw, side);
        for (const TriangleSet::RawHit &r : raw) {
            q.hits.push_back(makeHit(q, r.t, tris, r.triangle, node, world, drawable, instance));
        }
        return;
    }
    float t;
    uint32_t tri;
    if (tris.nearest(lo, ld, q.best, t, tri, side) && (!q.found || t < q.best)) {
        q.best = t;
        q.found = true;
        q.hit = makeHit(q, t, tris, tri, node, world, drawable, instance);
    }
}

// one instance of the first level of an instancer
void testInstance(Query &q, Instancer &in, const Instancer::Level &level, const Mat4 &world, int instance) {
    if (!crossesSphere(level.bounds.transformed(world), q.o, q.d, q.limit())) {
        return;
    }
    for (size_t p = 0; p < level.parts.size(); p++) {
        const InstancePart &part = level.parts[p];
        testMesh(q, part.drawable.mesh.get(), part.drawable.material.get(), world * part.local, in, (int)p, instance);
    }
}

void testInstancer(Query &q, Instancer &in, const Mat4 &world) {
    if (in.levels().empty() || in.count() == 0) {
        return;
    }
    const Instancer::Level &level = in.levels()[0];
    const std::vector<Mat4> &matrices = in.instances();
    for (size_t i = 0; i < matrices.size(); i++) {
        testInstance(q, in, level, world * matrices[i], (int)i);
    }
    const std::vector<Placement> &placements = in.placements();
    if (placements.empty() || level.bounds.empty()) {
        return;
    }
    // the cells, in the space of the instancer: their box of positions grown by the reach of an instance
    const Mat4 inv = inverse(world);
    const Vec3 lo = transformPoint(inv, q.o);
    const Vec3 ld = transformVector(inv, q.d);
    const Vec3 invD(1.0f / ld.x, 1.0f / ld.y, 1.0f / ld.z);
    const float reach = length(level.bounds.center) + level.bounds.radius;
    const int base = (int)matrices.size();
    for (const Instancer::Cell &cell : in.cells()) {
        Box b = cell.box;
        const Vec3 grow(reach * cell.maxScale);
        b.min -= grow;
        b.max += grow;
        if (!crossesBox(b, lo, invD, q.limit())) {
            continue;
        }
        for (uint32_t p = cell.begin; p < cell.end; p++) {
            testInstance(q, in, level, world * in.matrixOf(placements[p]), base + (int)p);
        }
    }
}

void visit(Node &n, const Mat4 &parent, Query &q, int depth) {
    if (depth > 64 || (n.isectMask() & q.mask) == 0 || n.type() == NodeType::BILLBOARD) {
        return;
    }
    if (!crossesSphere(n.bounds().transformed(parent), q.o, q.d, q.limit())) {
        return;
    }
    const Mat4 world = parent * n.matrix();
    if (n.type() == NodeType::GEODE) {
        const std::vector<Drawable> &ds = static_cast<Geode &>(n).drawables();
        for (size_t i = 0; i < ds.size(); i++) {
            testMesh(q, ds[i].mesh.get(), ds[i].material.get(), world, n, (int)i, -1);
        }
    } else if (n.type() == NodeType::INSTANCER) {
        testInstancer(q, static_cast<Instancer &>(n), world);
    }
    const std::vector<NodePtr> &kids = n.children();
    if (n.type() == NodeType::SWITCH) {
        auto &sw = static_cast<Switch &>(n);
        for (size_t i = 0; i < kids.size(); i++) {
            if (sw.isActive((int)i)) {
                visit(*kids[i], world, q, depth + 1);
            }
        }
    } else if (n.type() == NodeType::LOD) {
        if (!kids.empty()) {
            visit(*kids[0], world, q, depth + 1);
        }
    } else {
        for (const NodePtr &k : kids) {
            visit(*k, world, q, depth + 1);
        }
    }
}

} // namespace

bool intersect(Node &root, const Segment &segment, Hit &hit, uint32_t mask, Faces faces) {
    Query q;
    q.faces = faces;
    q.o = segment.start;
    q.d = segment.end - segment.start;
    q.mask = mask;
    if (dot(q.d, q.d) <= 0) {
        return false;
    }
    visit(root, Mat4(1.0f), q, 0);
    if (q.found) {
        hit = q.hit;
    }
    return q.found;
}

std::vector<Hit> intersectAll(Node &root, const Segment &segment, uint32_t mask, Faces faces) {
    Query q;
    q.faces = faces;
    q.o = segment.start;
    q.d = segment.end - segment.start;
    q.mask = mask;
    q.all = true;
    if (dot(q.d, q.d) > 0) {
        visit(root, Mat4(1.0f), q, 0);
    }
    std::sort(q.hits.begin(), q.hits.end(), [](const Hit &a, const Hit &b) {
        return a.distance < b.distance;
    });
    // a segment through an edge hits the two triangles of the edge: one hit
    const float eps = 1e-5f * length(q.d);
    std::vector<Hit> out;
    for (const Hit &h : q.hits) {
        const Hit *last = out.empty() ? nullptr : &out.back();
        if (last && last->node == h.node && last->drawable == h.drawable && last->instance == h.instance && h.distance - last->distance <= eps) {
            continue;
        }
        out.push_back(h);
    }
    return out;
}

} // namespace r4::scene
