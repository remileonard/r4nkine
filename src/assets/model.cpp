#include "r4/assets/model.h"

#include "r4/axes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

#include <glm/gtc/quaternion.hpp>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace r4::assets {

void Mesh::computeBounds() {
    bounds = Box{};
    for (const Vertex &v : vertices) {
        bounds.extend(v.position);
    }
}

void Mesh::computeNormals(float creaseDegrees) {
    if (primitive != Primitive::TRIANGLES || indices.size() < 3) {
        return;
    }
    size_t triangles = indices.size() / 3;
    std::vector<Vec3> area(triangles);
    std::vector<Vec3> dir(triangles);
    for (size_t t = 0; t < triangles; t++) {
        const Vec3 &a = vertices[indices[3 * t]].position;
        const Vec3 &b = vertices[indices[3 * t + 1]].position;
        const Vec3 &c = vertices[indices[3 * t + 2]].position;
        area[t] = cross(b - a, c - a);
        float l = length(area[t]);
        dir[t] = l > 0 ? area[t] / l : Vec3(0);
    }
    struct Less {
        bool operator()(const Vec3 &a, const Vec3 &b) const {
            return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
        }
    };
    std::map<Vec3, std::vector<uint32_t>, Less> around;
    for (size_t t = 0; t < triangles; t++) {
        for (int k = 0; k < 3; k++) {
            around[vertices[indices[3 * t + k]].position].push_back((uint32_t)t);
        }
    }
    float minCos = std::cos(radians(std::clamp(creaseDegrees, 0.0f, 180.0f)));
    std::vector<Vertex> out;
    out.reserve(vertices.size());
    std::map<std::pair<uint32_t, std::array<int32_t, 3>>, uint32_t> made;
    for (size_t t = 0; t < triangles; t++) {
        for (int k = 0; k < 3; k++) {
            uint32_t vi = indices[3 * t + k];
            Vec3 n(0);
            for (uint32_t u : around[vertices[vi].position]) {
                if (u == t || dot(dir[t], dir[u]) >= minCos) {
                    n += area[u];
                }
            }
            float l = length(n);
            n = l > 0 ? n / l : (length(dir[t]) > 0 ? dir[t] : axes::kUp);
            std::array<int32_t, 3> q = {(int32_t)std::lround(n.x * 4096), (int32_t)std::lround(n.y * 4096), (int32_t)std::lround(n.z * 4096)};
            auto it = made.find({vi, q});
            if (it == made.end()) {
                Vertex v = vertices[vi];
                v.normal = n;
                it = made.emplace(std::make_pair(vi, q), (uint32_t)out.size()).first;
                out.push_back(v);
            }
            indices[3 * t + k] = it->second;
        }
    }
    vertices = std::move(out);
}

Mat4 animatorMatrix(const Animator &a, double seconds) {
    const double turns = a.speed * seconds;
    // 0 at the rotation (translation) 0, 1 at the other end, smooth at the ends
    const float swing = (float)(0.5 - 0.5 * std::cos(2 * 3.14159265358979 * turns));
    switch (a.kind) {
    case Animator::Kind::ROTOR:
        return rotate(a.angle0 + (float)(2 * 3.14159265358979 * (turns - std::floor(turns))), a.axis0);
    case Animator::Kind::PENDULUM: {
        const glm::quat q0 = glm::angleAxis(a.angle0, normalize(a.axis0));
        const glm::quat q1 = glm::angleAxis(a.angle1, normalize(a.axis1));
        return glm::mat4_cast(glm::slerp(q0, q1, swing));
    }
    case Animator::Kind::SHUTTLE:
        return translate(a.translation0 + (a.translation1 - a.translation0) * swing);
    }
    return Mat4(1.0f);
}

bool Zone::contains(Vec3 p) const {
    for (const Vec4 &pl : planes) {
        if (dot(Vec3(pl), p) + pl.w > 0) {
            return false;
        }
    }
    return !planes.empty();
}

Box Model::bounds() const {
    Box box;
    if (nodes.empty()) {
        return box;
    }
    struct Item {
        int node;
        Mat4 m;
    };
    std::vector<Item> stack{{0, nodes[0].local}};
    while (!stack.empty()) {
        Item it = stack.back();
        stack.pop_back();
        const Node &n = nodes[it.node];
        for (int mi : n.meshes) {
            const Box &b = meshes[mi].bounds;
            if (b.empty()) {
                continue;
            }
            for (int c = 0; c < 8; c++) {
                box.extend(transformPoint(it.m, {c & 1 ? b.max.x : b.min.x, c & 2 ? b.max.y : b.min.y, c & 4 ? b.max.z : b.min.z}));
            }
        }
        for (int c : n.children) {
            if (c > 0 && c < (int)nodes.size()) {
                stack.push_back({c, it.m * nodes[c].local});
            }
        }
    }
    return box;
}

// the matrix from the space of the children of node to the space of the model (the parent of the root)
static Mat4 matrixUnder(const Model &model, int node) {
    std::vector<int> parent(model.nodes.size(), -1);
    for (int i = 0; i < (int)model.nodes.size(); i++) {
        for (int c : model.nodes[i].children) {
            if (c > 0 && c < (int)parent.size()) {
                parent[c] = i;
            }
        }
    }
    Mat4 m(1.0f);
    for (int n = node; n >= 0; n = parent[n]) {
        m = model.nodes[n].local * m;
    }
    return m;
}

int appendModel(Model &into, const Model &from, int parent, const Mat4 &local) {
    if (from.nodes.empty()) {
        return -1;
    }
    const int images = (int)into.images.size();
    const int materials = (int)into.materials.size();
    const int meshes = (int)into.meshes.size();
    const int nodes = (int)into.nodes.size();
    for (const Image &i : from.images) {
        into.images.push_back(i);
    }
    for (Material m : from.materials) {
        for (int *i : {&m.diffuseImage, &m.emissiveImage, &m.normalImage, &m.metallicRoughnessImage, &m.occlusionImage, &m.detailImage, &m.indexImage}) {
            if (*i >= 0) {
                *i += images;
            }
        }
        into.materials.push_back(m);
    }
    for (Mesh m : from.meshes) {
        if (m.material >= 0) {
            m.material += materials;
        }
        into.meshes.push_back(std::move(m));
    }
    for (Node n : from.nodes) {
        for (int &m : n.meshes) {
            m += meshes;
        }
        for (int &c : n.children) {
            c += nodes;
        }
        into.nodes.push_back(std::move(n));
    }
    into.nodes[nodes].local = local * into.nodes[nodes].local;
    if (parent >= 0 && parent < nodes) {
        into.nodes[parent].children.push_back(nodes);
    }
    // from the space of from to the space of into
    const Mat4 toInto = (parent >= 0 && parent < nodes ? matrixUnder(into, parent) : Mat4(1.0f)) * local;
    for (Route r : from.routes) {
        r.node = r.node >= 0 ? r.node + nodes : -1;
        r.vehicle = r.vehicle >= 0 ? r.vehicle + nodes : -1;
        r.toModel = toInto * r.toModel;
        into.routes.push_back(r);
    }
    for (View v : from.views) {
        const Vec3 d = transformVector(toInto, transformVector(axes::hprMatrix({v.heading, v.pitch, 0}), axes::kForward));
        v.eye = transformPoint(toInto, v.eye);
        v.heading = axes::headingOf(d);
        v.pitch = axes::pitchOf(d);
        into.views.push_back(v);
    }
    for (Animator a : from.animators) {
        a.node = a.node >= 0 ? a.node + nodes : -1;
        into.animators.push_back(a);
    }
    for (Zone z : from.zones) {
        z.node = z.node >= 0 ? z.node + nodes : -1;
        z.toModel = toInto * z.toModel;
        into.zones.push_back(z);
    }
    for (const Tether &t : from.tethers) {
        into.tethers.push_back(t);
    }
    return nodes;
}

static std::vector<std::string> &paths() {
    static std::vector<std::string> p;
    return p;
}

void addSearchPath(const std::string &folder) {
    if (folder.empty()) {
        return;
    }
    std::string f = folder;
    if (f.back() != '/' && f.back() != '\\') {
        f += '/';
    }
    paths().push_back(f);
}

const std::vector<std::string> &searchPaths() {
    return paths();
}

static bool fileExists(const std::string &p) {
    FILE *f = std::fopen(p.c_str(), "rb");
    if (!f) {
        return false;
    }
    std::fclose(f);
    return true;
}

int markSky(Model &model) {
    // the name of the file, its letters before its extension: sky, skydome, skybox, cloud or clouds (clouds.pfi, sky.int,
    // cloud5.inta; not skyscraper.rgb)
    auto isSky = [](const std::string &name) {
        const size_t slash = name.find_last_of("/\\");
        std::string stem;
        for (size_t i = slash == std::string::npos ? 0 : slash + 1; i < name.size() && name[i] != '.'; i++) {
            if (std::isalpha((unsigned char)name[i])) {
                stem += (char)std::tolower((unsigned char)name[i]);
            }
        }
        return stem == "sky" || stem == "skydome" || stem == "skybox" || stem == "cloud" || stem == "clouds";
    };
    int count = 0;
    for (Material &m : model.materials) {
        const bool sky = isSky(m.name) || (m.diffuseImage >= 0 && m.diffuseImage < (int)model.images.size() && isSky(model.images[m.diffuseImage].name));
        if (sky) {
            m.shading = Shading::UNLIT;
            m.castShadows = false;
            m.receiveShadows = false;
            count++;
        }
    }
    return count;
}

std::string findAsset(const std::string &dir, const std::string &name) {
    if (name.empty()) {
        return {};
    }
    if (name[0] == '/' || name[0] == '\\') {
        if (fileExists(name)) {
            return name;
        }
    } else {
        if (fileExists(dir + name)) {
            return dir + name;
        }
        // a path from the folder above (models/x.flt names texture/y.rgb, beside models/)
        if (fileExists(dir + "../" + name)) {
            return dir + "../" + name;
        }
        for (const std::string &p : paths()) {
            if (fileExists(p + name)) {
                return p + name;
            }
        }
    }
    size_t s = name.find_last_of("/\\");
    std::string base = s == std::string::npos ? name : name.substr(s + 1);
    // the ends of the path, from the longest: a database copied with its folders ("/DATABASE/town/texture/road.rgb" in
    // town/texture/road.rgb, next to the file or above it, or on the search paths)
    for (size_t i = name.find_first_of("/\\", 1); i != std::string::npos && i < s; i = name.find_first_of("/\\", i + 1)) {
        const std::string tail = name.substr(i + 1);
        for (const std::string &p : {dir + tail, dir + "../" + tail}) {
            if (fileExists(p)) {
                return p;
            }
        }
        for (const std::string &p : paths()) {
            if (fileExists(p + tail)) {
                return p + tail;
            }
        }
    }
    for (const std::string &p : {dir + base, dir + "../textures/" + base, dir + "textures/" + base, base}) {
        if (fileExists(p)) {
            return p;
        }
    }
    for (const std::string &p : paths()) {
        if (fileExists(p + base)) {
            return p + base;
        }
    }
    return {};
}

static std::string extensionOf(const std::string &path) {
    size_t dot = path.find_last_of('.');
    size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        return {};
    }
    std::string e = path.substr(dot + 1);
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) {
        return (char)std::tolower(c);
    });
    return e;
}

std::vector<std::string> modelExtensions() {
    std::vector<std::string> own{"obj", "d", "ydl", "defs", "bin", "pfb", "dwb", "gset", "flt", "cflt", "sv", "iv", "gltf", "glb", "ad", "perfly", "hrc"};
    std::vector<std::string> all = own;
    for (const std::string &e : assimpExtensions()) {
        if (std::find(own.begin(), own.end(), e) == own.end()) {
            all.push_back(e);
        }
    }
    return all;
}

std::shared_ptr<Model> loadModel(const std::string &path, std::string *error) {
    std::string ext = extensionOf(path);
    if (ext == "obj") {
        return loadOBJ(path, error);
    }
    if (ext == "d") {
        return loadGObj(path, error);
    }
    if (ext == "ydl" || ext == "defs") {
        return loadYAODL(path, error);
    }
    if (ext == "bin") {
        return loadFlipBin(path, error);
    }
    if (ext == "pfb") {
        return loadPFB(path, error);
    }
    if (ext == "dwb") {
        return loadDWB(path, error);
    }
    if (ext == "gset") {
        return loadGSet(path, error);
    }
    if (ext == "flt" || ext == "cflt") {
        return loadFLT(path, error);
    }
    if (ext == "sv") {
        return loadSV(path, error);
    }
    if (ext == "iv") {
        return loadInventor(path, error);
    }
    if (ext == "hrc") {
        return loadHRC(path, error);
    }
    if (ext == "ad") {
        return loadAircraft(path, error);
    }
    if (ext == "perfly") {
        return loadPerfly(path, error);
    }
    if (ext == "gltf" || ext == "glb") {
        std::string why;
        std::shared_ptr<Model> model = loadGLTF(path, &why);
        // glTF 1.0 (2015-2017, shaders and techniques of WebGL): Assimp reads it, cgltf does not
        if (!model && why.find("1.0") != std::string::npos) {
            if (!assimpExtensions().empty()) {
                return loadAssimp(path, error);
            }
            why += " without Assimp (R4_WITH_ASSIMP): use the glTF 2.0 version of the file";
        }
        if (!model && error) {
            *error = why;
        }
        return model;
    }
    // the formats without a loader of R4nkine
    return loadAssimp(path, error);
}

static bool readFile(const std::string &path, std::vector<uint8_t> &data) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    data.resize(size > 0 ? (size_t)size : 0);
    bool ok = size >= 0 && std::fread(data.data(), 1, data.size(), f) == data.size();
    std::fclose(f);
    return ok;
}

static unsigned be16(const uint8_t *p) {
    return (unsigned)p[0] << 8 | p[1];
}
static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// SGI images: verbatim or RLE, 1 or 2 bytes per channel, rows from the bottom
static bool loadSGI(const std::vector<uint8_t> &d, Image &img, std::string *error) {
    if (d.size() < 512 || be16(&d[0]) != 474) {
        if (error) {
            *error = "not an SGI image";
        }
        return false;
    }
    int rle = d[2];
    int bpc = d[3];
    int w = (int)be16(&d[6]);
    int h = (int)be16(&d[8]);
    int zs = (int)be16(&d[10]);
    // the dimension: 1 a row, 2 an image of one channel, 3 an image of zs channels
    if (be16(&d[4]) < 2) {
        h = 1;
    }
    if (be16(&d[4]) < 3) {
        zs = 1;
    }
    if (w <= 0 || h <= 0 || zs <= 0 || zs > 4 || (bpc != 1 && bpc != 2)) {
        if (error) {
            *error = "unsupported SGI image";
        }
        return false;
    }
    uint32_t pixmax = be32(&d[16]);
    if (bpc == 1 || pixmax == 0) {
        pixmax = bpc == 1 ? 255 : 65535;
    }
    img.width = w;
    img.height = h;
    img.channels = zs;
    img.pixels.assign((size_t)w * h * zs, 0);
    std::vector<unsigned> row(w);
    auto store = [&](int y, int z) {
        for (int x = 0; x < w; x++) {
            unsigned v = row[x] * 255u / pixmax;
            img.pixels[((size_t)y * w + x) * zs + z] = (uint8_t)std::min(v, 255u);
        }
    };
    if (!rle) {
        size_t need = 512 + (size_t)w * h * zs * bpc;
        if (d.size() < need) {
            if (error) {
                *error = "truncated SGI image";
            }
            return false;
        }
        for (int z = 0; z < zs; z++) {
            for (int y = 0; y < h; y++) {
                const uint8_t *p = &d[512 + (((size_t)z * h + y) * w) * bpc];
                for (int x = 0; x < w; x++) {
                    row[x] = bpc == 1 ? p[x] : be16(p + 2 * x);
                }
                store(y, z);
            }
        }
        return true;
    }
    size_t tables = 512 + (size_t)h * zs * 8;
    if (d.size() < tables) {
        if (error) {
            *error = "truncated SGI image";
        }
        return false;
    }
    for (int z = 0; z < zs; z++) {
        for (int y = 0; y < h; y++) {
            size_t k = (size_t)z * h + y;
            size_t off = be32(&d[512 + k * 4]);
            size_t len = be32(&d[512 + (size_t)h * zs * 4 + k * 4]);
            if (off + len > d.size()) {
                if (error) {
                    *error = "bad SGI RLE table";
                }
                return false;
            }
            const uint8_t *p = &d[off];
            const uint8_t *end = p + len;
            int x = 0;
            auto next = [&]() -> int {
                if (p + bpc > end) {
                    return -1;
                }
                int v = bpc == 1 ? *p : (int)be16(p);
                p += bpc;
                return v;
            };
            while (x < w) {
                int c = next();
                if (c < 0) {
                    break;
                }
                int count = c & 0x7f;
                if (!count) {
                    break;
                }
                if (c & 0x80) {
                    for (; count > 0 && x < w; count--) {
                        int v = next();
                        if (v < 0) {
                            break;
                        }
                        row[x++] = (unsigned)v;
                    }
                } else {
                    int v = next();
                    if (v < 0) {
                        break;
                    }
                    for (; count > 0 && x < w; count--) {
                        row[x++] = (unsigned)v;
                    }
                }
            }
            for (; x < w; x++) {
                row[x] = 0;
            }
            store(y, z);
        }
    }
    return true;
}

// binary PPM (P6) and PGM (P5), 8 bits; their rows are from the top
static bool loadPNM(const std::vector<uint8_t> &d, Image &img, std::string *error) {
    size_t pos = 2;
    int values[3];
    int n = 0;
    while (n < 3 && pos < d.size()) {
        if (d[pos] == '#') {
            while (pos < d.size() && d[pos] != '\n') {
                pos++;
            }
        } else if (std::isdigit(d[pos])) {
            int v = 0;
            while (pos < d.size() && std::isdigit(d[pos])) {
                v = v * 10 + (d[pos++] - '0');
            }
            values[n++] = v;
            continue;
        }
        pos++;
    }
    int channels = d[1] == '6' ? 3 : 1;
    if (n < 3 || values[2] != 255 || values[0] <= 0 || values[1] <= 0 || pos + (size_t)values[0] * values[1] * channels > d.size()) {
        if (error) {
            *error = "unsupported PNM image";
        }
        return false;
    }
    img.width = values[0];
    img.height = values[1];
    img.channels = channels;
    img.pixels.resize((size_t)img.width * img.height * channels);
    size_t rowBytes = (size_t)img.width * channels;
    for (int y = 0; y < img.height; y++) {
        std::memcpy(&img.pixels[(size_t)(img.height - 1 - y) * rowBytes], &d[pos + (size_t)y * rowBytes], rowBytes);
    }
    return true;
}

// the scrambled RGBA 5551 images of perfly.face (.5551E): "SEn", the count of inserted bytes, width, height, then the bytes xor'ed with 13 plus their position,
// junk runs inserted between the image runs, written from the last byte back to the first
static void numbers5551E(unsigned &s, unsigned &count, unsigned &skip) {
    const unsigned X = 10733;
    const unsigned Y = 951;
    count = ((X >> s) + (Y << s)) % 0x7fffffffu;
    skip = ((X << s) + (Y >> s)) % 37;
    s = (s + 5) % 7;
}

static bool load5551E(const std::vector<uint8_t> &in, Image &img, std::string *error) {
    if (in.size() < 15 || std::memcmp(in.data(), "SEn", 3) != 0) {
        if (error) {
            *error = "not a 5551E image";
        }
        return false;
    }
    int w = (int)be32(&in[7]);
    int h = (int)be32(&in[11]);
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) {
        if (error) {
            *error = "bad 5551E size";
        }
        return false;
    }
    std::vector<uint8_t> out((size_t)w * h * 2, 0);
    long pos = (long)out.size() - 1;
    unsigned s = 2;
    unsigned count;
    unsigned skip;
    numbers5551E(s, count, skip);
    for (size_t i = 0; i + 15 < in.size() && pos >= 0; i++) {
        uint8_t b = (uint8_t)(in[15 + i] ^ ((13 + i) & 0xff));
        if (count) {
            count--;
            out[pos--] = b;
        } else if (skip) {
            skip--;
        } else {
            numbers5551E(s, count, skip);
            out[pos--] = b;
        }
    }
    img.width = w;
    img.height = h;
    img.channels = 4;
    img.pixels.resize((size_t)w * h * 4);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        unsigned v = (unsigned)out[2 * i] << 8 | out[2 * i + 1];
        img.pixels[4 * i] = (uint8_t)(((v >> 11) & 31) * 255 / 31);
        img.pixels[4 * i + 1] = (uint8_t)(((v >> 6) & 31) * 255 / 31);
        img.pixels[4 * i + 2] = (uint8_t)(((v >> 1) & 31) * 255 / 31);
        img.pixels[4 * i + 3] = v & 1 ? 255 : 0;
    }
    return true;
}

// Performer fast images (.pfi), the textures of the .pfb of Performer 2.x: a header of words (big-endian): the magic 0xdb0fdb00, a
// version, the size of the header, the size of the data, then the width, the height, the depth and the components; the texels
// interleaved, one byte for each component, the rows from the bottom; the levels of a mipmap (when there are) follow the first.
static bool loadPFI(const std::vector<uint8_t> &d, Image &img, std::string *error) {
    auto fail = [&](const char *why) {
        if (error) {
            *error = why;
        }
        return false;
    };
    if (d.size() < 32 || be32(&d[0]) != 0xdb0fdb00u) {
        return fail("not a Performer image");
    }
    const uint32_t header = be32(&d[8]);
    const uint32_t bytes = be32(&d[12]);
    const uint32_t w = be32(&d[16]);
    const uint32_t h = be32(&d[20]);
    const uint32_t depth = be32(&d[24]);
    const uint32_t comps = be32(&d[28]);
    if (w == 0 || h == 0 || w > 16384 || h > 16384 || depth != 1 || comps < 1 || comps > 4) {
        return fail("unsupported Performer image");
    }
    const size_t need = (size_t)w * h * comps;
    if (header < 32 || bytes < need || header + need > d.size()) {
        return fail("truncated Performer image");
    }
    img.width = (int)w;
    img.height = (int)h;
    img.channels = (int)comps;
    img.pixels.assign(d.begin() + header, d.begin() + header + need);
    return true;
}

bool decodeImageStb(const uint8_t *data, size_t size, Image &img, std::string *error);

bool decodeImage(const uint8_t *data, size_t size, Image &img, std::string *error) {
    std::vector<uint8_t> d(data, data + size);
    bool ok;
    if (size >= 2 && be16(data) == 474) {
        ok = loadSGI(d, img, error);
    } else if (size >= 2 && data[0] == 'P' && (data[1] == '6' || data[1] == '5')) {
        ok = loadPNM(d, img, error);
    } else if (size >= 3 && std::memcmp(data, "SEn", 3) == 0) {
        ok = load5551E(d, img, error);
    } else if (size >= 4 && be32(data) == 0xdb0fdb00u) {
        ok = loadPFI(d, img, error);
    } else {
        ok = decodeImageStb(data, size, img, error);
    }
    return ok;
}

bool loadImage(const std::string &path, Image &img, std::string *error) {
    std::vector<uint8_t> data;
    if (!readFile(path, data)) {
        if (error) {
            *error = "cannot read " + path;
        }
        return false;
    }
    img = Image{};
    img.name = path;
    bool ok = decodeImage(data.data(), data.size(), img, error);
    if (!ok && error) {
        *error = path + ": " + *error;
    }
    return ok;
}

} // namespace r4::assets
