// hrc_loader.cpp - the binary model files of Softimage 3D (.hrc), big-endian and Y-up: a header with the list of the fields of
// each structure ("PROT"), then the models ("HRCH"), each with its polygons, its transform, its materials, its children and the
// next model. No document of the format: it is read as the files of Viewpoint show it (polygon meshes and null models; not the
// patches, the splines and the textures).
#include "polygon.h"
#include "r4/assets/model.h"
#include "r4/axes.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>

namespace r4::assets {

namespace {

// the numbers of the structures in the header
enum Structure {
    MODEL = 5,
    MESH = 8,
    POLYGON = 10,
    POLYGON_NODE = 11,
    MATERIAL = 13
};

enum ModelType {
    NULL_MODEL = 0,
    POLYGON_MESH = 4
};

class HrcReader {
public:
    HrcReader(std::string data, Model &model) : data_(std::move(data)), model_(model) {
    }

    void read() {
        if (data_.size() < 92 || data_.compare(0, 4, "S\x80\xf6\x34", 4) != 0 || data_.compare(88, 4, "PROT") != 0) {
            throw std::runtime_error("not a binary Softimage model");
        }
        at_ = 92;
        readHeader();
        readModels(0, -1, 0);
    }

private:
    void need(size_t bytes) const {
        if (bytes > data_.size() - at_) {
            throw std::runtime_error("the file ends too early");
        }
    }

    unsigned int u16() {
        need(2);
        const unsigned int v = (uint8_t)data_[at_] << 8 | (uint8_t)data_[at_ + 1];
        at_ += 2;
        return v;
    }

    uint32_t u32() {
        const uint32_t high = u16();
        return high << 16 | u16();
    }

    float f32() {
        const uint32_t bits = u32();
        float f;
        std::memcpy(&f, &bits, 4);
        if (!std::isfinite(f)) {
            throw std::runtime_error("a number that is not finite");
        }
        return f;
    }

    Vec3 vec3() {
        const float x = f32();
        const float y = f32();
        const float z = f32();
        return {x, y, z};
    }

    std::string text() {
        const size_t end = data_.find('\0', at_);
        if (end == std::string::npos) {
            throw std::runtime_error("the file ends too early");
        }
        std::string s = data_.substr(at_, end - at_);
        at_ = end + 1;
        return s;
    }

    // a count of elements of at least so many bytes
    size_t count(size_t bytes) {
        const size_t n = longCounts_ ? u32() : u16();
        if (n > (data_.size() - at_) / bytes) {
            throw std::runtime_error("the file ends too early");
        }
        return n;
    }

    void skip(size_t bytes) {
        need(bytes);
        at_ += bytes;
    }

    bool has(int structure, unsigned int field) const {
        auto it = fields_.find(structure);
        return it != fields_.end() && std::find(it->second.begin(), it->second.end(), field) != it->second.end();
    }

    void readHeader() {
        need(4);
        while (data_.compare(at_, 4, "HRCH") != 0) {
            const int structure = (int)u16();
            if (structure == 0) {
                continue;
            }
            const unsigned int n = u16();
            for (unsigned int i = 0; i < n; i++) {
                fields_[structure].push_back(u16());
            }
            need(4);
        }
        at_ += 4;
        nodeNormals_ = has(POLYGON_NODE, 2);
        nodeUVs_ = has(POLYGON_NODE, 4);
        polygonExtra_ = has(POLYGON, 4);
        // the version 2.1 writes the counts and the indices of the meshes in 16 bits, the later ones in 32
        longCounts_ = has(MESH, 7);
        longIndices_ = has(POLYGON_NODE, 3);
        modelFlag_ = has(MODEL, 12);
        materialFlags_ = has(MATERIAL, 14);
        // the end of a material and of a model, not read
        materialEnd_ = has(MATERIAL, 18) ? 55 : 8;
        modelEnd_ = has(MODEL, 23) ? 26 : has(MODEL, 14) ? 18 : 0;
    }

    // a model, its children, then the models next to it
    void readModels(int parent, int material, int depth) {
        if (depth > 200) {
            throw std::runtime_error("too many levels");
        }
        do {
            int own = material;
            const int node = readModel(parent, own);
            if (u16() != 0) {
                readModels(node, own, depth + 1);
            }
        } while (u16() != 0);
    }

    struct Corner {
        uint32_t vertex = 0;
        Vec3 normal{0, 0, 0};
        Vec2 uv;
    };
    struct Polygon {
        std::vector<Corner> corners;
        unsigned int material = 0;
    };

    // material: the one of the parent, which a model without a material takes; then the one for its children
    int readModel(int parent, int &material) {
        const std::string name = text();
        const unsigned int type = u16();
        if (type != NULL_MODEL && type != POLYGON_MESH) {
            throw std::runtime_error("the model " + name + " is not a polygon mesh (type " + std::to_string(type) + ")");
        }
        float crease = 60;
        std::vector<Vec3> points;
        std::vector<Polygon> polygons;
        if (type == POLYGON_MESH) {
            skip(2);
            crease = f32();
            points.resize(count(14));
            for (Vec3 &p : points) {
                p = vec3();
                skip(2);
            }
            polygons.resize(count(4));
            for (Polygon &polygon : polygons) {
                readPolygon(polygon, points.size());
            }
            if ((longCounts_ ? u32() : u16()) != 0) {
                throw std::runtime_error("the edges of the model " + name + " are not supported");
            }
        }
        if (modelFlag_) {
            skip(2);
        }
        const Vec3 size = vec3();
        const Vec3 turn = vec3();
        const Vec3 position = vec3();
        const int firstMaterial = (int)model_.materials.size();
        const unsigned int materials = u16();
        skip(2);
        for (unsigned int i = 0; i < materials; i++) {
            readMaterial();
        }
        skip(modelEnd_);
        if (materials > 0) {
            material = firstMaterial;
        }

        Node node;
        node.name = name;
        node.local = translate(position) * rotate(radians(turn.z), {0, 0, 1}) * rotate(radians(turn.y), {0, 1, 0}) * rotate(radians(turn.x), {1, 0, 0}) * scale(size);
        for (unsigned int i = 0; i < std::max(materials, 1u); i++) {
            Mesh mesh = meshOf(points, polygons, i, materials);
            if (mesh.indices.empty()) {
                continue;
            }
            mesh.name = name;
            mesh.material = materials > 0 ? firstMaterial + (int)i : material;
            if (!nodeNormals_) {
                mesh.computeNormals(crease);
            }
            mesh.computeBounds();
            node.meshes.push_back((int)model_.meshes.size());
            model_.meshes.push_back(std::move(mesh));
        }
        const int index = (int)model_.nodes.size();
        model_.nodes.push_back(std::move(node));
        model_.nodes[parent].children.push_back(index);
        return index;
    }

    void readPolygon(Polygon &polygon, size_t points) {
        polygon.corners.resize(u16());
        for (Corner &c : polygon.corners) {
            c.vertex = longIndices_ ? u32() : u16();
            if (c.vertex >= points) {
                throw std::runtime_error("a polygon with a vertex that does not exist");
            }
            if (nodeNormals_) {
                c.normal = vec3();
            }
            if (nodeUVs_) {
                c.uv.x = f32();
                c.uv.y = f32();
            }
        }
        polygon.material = u16();
        if (polygonExtra_) {
            skip(2);
        }
    }

    void readMaterial() {
        Material m;
        m.name = text();
        // the files of Viewpoint have names without a readable character
        const bool readable = std::all_of(m.name.begin(), m.name.end(), [](unsigned char c) {
            return c >= 32 && c < 127;
        });
        if (!readable || m.name.empty()) {
            m.name = "material " + std::to_string(model_.materials.size());
        }
        // the shading, and two fields that are 0
        skip(materialFlags_ ? 8 : 2);
        m.ambient = vec3();
        m.diffuse = Vec4(vec3(), 1.0f);
        m.specular = vec3();
        m.shininess = std::clamp(f32(), 1.0f, 256.0f);
        // the reflection
        skip(4);
        const float transparency = std::clamp(f32(), 0.0f, 1.0f);
        if (transparency > 0) {
            m.diffuse.w = 1 - transparency;
            m.alpha = AlphaMode::BLEND;
        }
        // the refraction
        skip(4 + materialEnd_);
        model_.materials.push_back(m);
    }

    // the polygons of a material; the first material takes those of the materials that do not exist
    Mesh meshOf(const std::vector<Vec3> &points, const std::vector<Polygon> &polygons, unsigned int material, unsigned int materials) const {
        Mesh mesh;
        for (const Polygon &polygon : polygons) {
            if ((polygon.material < materials ? polygon.material : 0) != material) {
                continue;
            }
            std::vector<Vec3> corners;
            for (const Corner &c : polygon.corners) {
                corners.push_back(points[c.vertex]);
            }
            Vec3 face(0.0f);
            for (size_t i = 0; i < corners.size(); i++) {
                face += cross(corners[i] - corners[0], corners[(i + 1) % corners.size()] - corners[0]);
            }
            if (corners.size() < 3 || length(face) < 1e-12f) {
                continue;
            }
            face = normalize(face);
            const uint32_t base = (uint32_t)mesh.vertices.size();
            for (size_t i = 0; i < corners.size(); i++) {
                const Corner &c = polygon.corners[i];
                Vertex v;
                v.position = corners[i];
                v.normal = length(c.normal) > 1e-6f ? normalize(c.normal) : face;
                v.uv = c.uv;
                mesh.vertices.push_back(v);
            }
            for (int i : earTriangles(corners, face)) {
                mesh.indices.push_back(base + (uint32_t)i);
            }
        }
        return mesh;
    }

    std::string data_;
    Model &model_;
    size_t at_ = 0;
    std::map<int, std::vector<unsigned int>> fields_;
    bool nodeNormals_ = false;
    bool nodeUVs_ = false;
    bool polygonExtra_ = false;
    bool longCounts_ = true;
    bool longIndices_ = true;
    bool modelFlag_ = false;
    bool materialFlags_ = false;
    size_t materialEnd_ = 0;
    size_t modelEnd_ = 0;
};

} // namespace

std::shared_ptr<Model> loadHRC(const std::string &path, std::string *error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) {
            *error = "cannot read " + path;
        }
        return nullptr;
    }
    auto model = std::make_shared<Model>();
    model->source = path;
    Node root;
    root.name = path;
    root.local = axes::fromYUpMatrix();
    model->nodes.push_back(root);
    try {
        HrcReader(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), *model).read();
        if (model->meshes.empty()) {
            throw std::runtime_error("nothing to draw");
        }
    } catch (const std::exception &e) {
        if (error) {
            *error = path + ": " + e.what();
        }
        return nullptr;
    }
    return model;
}

} // namespace r4::assets
