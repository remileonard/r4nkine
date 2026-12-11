// sv_loader.cpp - the SuperViewer model files of SGI (.sv): a text file of lights, materials (ambient, diffuse, specular,
// shininess, emission), textures (an id and an SGI image), and models: "model NAME" ... "endmodel", each with its current material,
// texture, "texture_env" and "backface", and its polygons: "poly3dn N [textured]" (x y z, the normal, then u v) or
// "poly3d N [textured]" (x y z, then u v); "concave" before a polygon that is not convex. A line that starts with /* is a comment.
// The polygons are cut into triangles by ears in their plane, so the concave ones are right too.
#include "polygon.h"
#include "r4/assets/model.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>
#include <utility>

namespace r4::assets {

// the triangles of a simple polygon (convex or not), by ears in the plane of its normal; indices in the polygon
std::vector<int> earTriangles(const std::vector<Vec3> &poly, Vec3 normal) {
    const int n = (int)poly.size();
    std::vector<int> out;
    if (n < 3) {
        return out;
    }
    // the polygon in 2D: the plane of its largest normal axis, turned so that it runs counterclockwise
    const Vec3 a{std::fabs(normal.x), std::fabs(normal.y), std::fabs(normal.z)};
    const int drop = a.x >= a.y && a.x >= a.z ? 0 : a.y >= a.z ? 1 : 2;
    std::vector<Vec2> q(n);
    for (int i = 0; i < n; i++) {
        const Vec3 &p = poly[i];
        q[i] = drop == 0 ? Vec2(p.y, p.z) : drop == 1 ? Vec2(p.z, p.x) : Vec2(p.x, p.y);
    }
    float area = 0;
    for (int i = 0; i < n; i++) {
        const Vec2 &u = q[i];
        const Vec2 &w = q[(i + 1) % n];
        area += u.x * w.y - w.x * u.y;
    }
    auto cross2 = [](Vec2 o, Vec2 u, Vec2 w) {
        return (u.x - o.x) * (w.y - o.y) - (u.y - o.y) * (w.x - o.x);
    };
    std::vector<int> left(n);
    for (int i = 0; i < n; i++) {
        left[i] = area >= 0 ? i : n - 1 - i;
    }
    int guard = 0;
    while (left.size() > 3 && guard++ < 4 * n * n) {
        const int m = (int)left.size();
        bool cut = false;
        for (int i = 0; i < m && !cut; i++) {
            const int i0 = left[(i + m - 1) % m];
            const int i1 = left[i];
            const int i2 = left[(i + 1) % m];
            if (cross2(q[i0], q[i1], q[i2]) <= 0) {
                continue; // a reflex corner is no ear
            }
            bool inside = false;
            for (int k = 0; k < m && !inside; k++) {
                const int j = left[k];
                if (j == i0 || j == i1 || j == i2) {
                    continue;
                }
                inside = cross2(q[i0], q[i1], q[j]) >= 0 && cross2(q[i1], q[i2], q[j]) >= 0 && cross2(q[i2], q[i0], q[j]) >= 0;
            }
            if (!inside) {
                out.insert(out.end(), {i0, i1, i2});
                left.erase(left.begin() + i);
                cut = true;
            }
        }
        if (!cut) {
            break; // degenerate: the rest as a fan
        }
    }
    for (size_t i = 1; i + 1 < left.size(); i++) {
        out.insert(out.end(), {left[0], left[i], left[i + 1]});
    }
    // back to the order of the file (the winding of its faces)
    if (area < 0) {
        for (size_t t = 0; t + 2 < out.size(); t += 3) {
            std::swap(out[t + 1], out[t + 2]);
        }
    }
    return out;
}

namespace {

struct SvVertex {
    Vec3 p;
    Vec3 n;
    Vec2 uv;
};

} // namespace

std::shared_ptr<Model> loadSV(const std::string &path, std::string *error) {
    std::ifstream in(path);
    if (!in) {
        if (error) {
            *error = "cannot read " + path;
        }
        return nullptr;
    }
    const size_t slash = path.find_last_of("/\\");
    const std::string dir = slash == std::string::npos ? "" : path.substr(0, slash + 1);
    auto model = std::make_shared<Model>();
    model->source = path;
    Node root;
    root.name = path;
    model->nodes.push_back(root);

    std::map<int, Material> materialDefs;
    std::map<int, int> textureDefs; // id -> image, -1: not found
    std::map<std::tuple<int, int, bool, bool>, int> materials;
    int currentMaterial = -1;
    int currentTexture = -1;
    bool backface = false;        // on: the back faces are shown (the wheels and the roof of flint.sv face inward)
    bool backfaceDefault = false; // "backface" before the models: for all of them (x29.sv)
    bool transparent = false;     // "transparent 1": the canopy of x29.sv, seen through
    int node = -1;
    std::map<int, int> meshOf; // material -> mesh, in the current model

    auto materialIndex = [&](bool textured) {
        const int tex = textured ? currentTexture : -1;
        const auto key = std::make_tuple(currentMaterial, tex, backface, transparent);
        auto it = materials.find(key);
        if (it != materials.end()) {
            return it->second;
        }
        Material m;
        auto def = materialDefs.find(currentMaterial);
        if (def != materialDefs.end()) {
            m = def->second;
        }
        m.name = "material " + std::to_string(currentMaterial) + (tex >= 0 ? " texture " + std::to_string(tex) : "");
        auto t = textureDefs.find(tex);
        if (t != textureDefs.end() && t->second >= 0) {
            m.diffuseImage = t->second;
            m.textureModulatesEmission = true;
            if (model->images[t->second].channels == 2 || model->images[t->second].channels == 4) {
                m.alpha = AlphaMode::MASK;
            }
        }
        m.doubleSided = backface;
        if (transparent) {
            m.alpha = AlphaMode::BLEND;
            m.diffuse.w = 0.5f;
        }
        const int index = (int)model->materials.size();
        model->materials.push_back(m);
        materials[key] = index;
        return index;
    };

    std::string line;
    int lineNumber = 0;
    auto fail = [&](const std::string &why) {
        if (error) {
            *error = path + ": line " + std::to_string(lineNumber) + ": " + why;
        }
        return nullptr;
    };
    while (std::getline(in, line)) {
        lineNumber++;
        std::istringstream words(line);
        std::string kw;
        if (!(words >> kw) || kw.compare(0, 2, "/*") == 0) {
            continue;
        }
        if (kw == "material") {
            int id;
            words >> id;
            float v[13];
            int count = 0;
            while (count < 13 && words >> v[count]) {
                count++;
            }
            if (count >= 13) {
                Material m;
                m.ambient = {v[0], v[1], v[2]};
                m.diffuse = {v[3], v[4], v[5], 1};
                m.specular = {v[6], v[7], v[8]};
                m.shininess = v[9];
                m.emissive = {v[10], v[11], v[12]};
                materialDefs[id] = m;
            } else {
                currentMaterial = id;
            }
        } else if (kw == "texture") {
            int id;
            words >> id;
            std::string file;
            if (words >> file) {
                Image img;
                std::string why;
                const std::string found = findAsset(dir, file);
                int image = -1;
                if (!found.empty() && loadImage(found, img, &why)) {
                    img.name = file;
                    image = (int)model->images.size();
                    model->images.push_back(std::move(img));
                } else {
                    std::fprintf(stderr, "r4: sv: texture %s not found\n", file.c_str());
                }
                textureDefs[id] = image;
            } else {
                currentTexture = id;
            }
        } else if (kw == "backface") {
            std::string v;
            words >> v;
            backface = v == "on";
            if (node < 0) {
                backfaceDefault = backface;
            }
        } else if (kw == "transparent") {
            int v = 0;
            words >> v;
            transparent = v != 0;
        } else if (kw == "trans_init" && node >= 0) {
            // the model moved from where it is modeled (the head of the pilot of x29.sv, a sphere at the origin)
            Vec3 t(0.0f);
            words >> t.x >> t.y >> t.z;
            model->nodes[node].local = translate(t) * model->nodes[node].local;
        } else if (kw == "model") {
            std::string name;
            words >> name;
            if (name.size() >= 2 && name.front() == '\'' && name.back() == '\'') {
                name = name.substr(1, name.size() - 2);
            }
            Node n;
            n.name = name;
            node = (int)model->nodes.size();
            model->nodes.push_back(n);
            model->nodes[0].children.push_back(node);
            meshOf.clear();
            currentMaterial = currentTexture = -1;
            backface = backfaceDefault;
            transparent = false;
        } else if (kw == "endmodel") {
            node = -1;
        } else if (kw == "poly3dn" || kw == "poly3d") {
            int count = 0;
            std::string flag;
            words >> count >> flag;
            const bool normals = kw == "poly3dn";
            const bool textured = flag == "textured";
            std::vector<SvVertex> poly;
            for (int i = 0; i < count && std::getline(in, line); i++) {
                lineNumber++;
                std::istringstream v(line);
                SvVertex sv;
                v >> sv.p.x >> sv.p.y >> sv.p.z;
                if (normals) {
                    v >> sv.n.x >> sv.n.y >> sv.n.z;
                }
                if (textured) {
                    v >> sv.uv.x >> sv.uv.y;
                }
                if (!v) {
                    return fail("a vertex of " + std::to_string(count) + " numbers expected");
                }
                poly.push_back(sv);
            }
            // a polygon closed by its first vertex again
            if (poly.size() > 3 && length(poly.front().p - poly.back().p) < 1e-6f) {
                poly.pop_back();
            }
            Vec3 face(0.0f);
            for (size_t i = 0; i < poly.size(); i++) {
                const Vec3 &u = poly[i].p;
                const Vec3 &w = poly[(i + 1) % poly.size()].p;
                face += Vec3((u.y - w.y) * (u.z + w.z), (u.z - w.z) * (u.x + w.x), (u.x - w.x) * (u.y + w.y));
            }
            if (length(face) < 1e-12f || poly.size() < 3) {
                continue;
            }
            face = normalize(face);
            if (node < 0) {
                Node n;
                n.name = "polygons";
                node = (int)model->nodes.size();
                model->nodes.push_back(n);
                model->nodes[0].children.push_back(node);
            }
            const int mat = materialIndex(textured);
            auto it = meshOf.find(mat);
            if (it == meshOf.end()) {
                Mesh mesh;
                mesh.name = model->nodes[node].name;
                mesh.material = mat;
                it = meshOf.emplace(mat, (int)model->meshes.size()).first;
                model->nodes[node].meshes.push_back(it->second);
                model->meshes.push_back(std::move(mesh));
            }
            Mesh &mesh = model->meshes[it->second];
            const uint32_t base = (uint32_t)mesh.vertices.size();
            for (const SvVertex &sv : poly) {
                Vertex v;
                v.position = sv.p;
                v.normal = normals && length(sv.n) > 1e-6f ? normalize(sv.n) : face;
                v.uv = sv.uv;
                mesh.vertices.push_back(v);
            }
            std::vector<Vec3> points;
            for (const SvVertex &sv : poly) {
                points.push_back(sv.p);
            }
            for (int i : earTriangles(points, face)) {
                mesh.indices.push_back(base + (uint32_t)i);
            }
        }
        // light, background_color, window, eye_distance: the viewer, not the model; concave: every polygon is cut by ears;
        // origin: the pivot of a model (its points are in the frame of the file); environment_map: a reflection, not read
    }
    for (Mesh &m : model->meshes) {
        m.computeBounds();
    }
    if (model->meshes.empty()) {
        if (error) {
            *error = path + ": no polygon";
        }
        return nullptr;
    }
    return model;
}

} // namespace r4::assets
