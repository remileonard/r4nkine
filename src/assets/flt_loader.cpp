// flt_loader.cpp - OpenFlight (.flt) 14.2 and the older versions 11 and 12, and the compressed OpenFlight of the SGI demos
// (.cflt: the names compressed by their beginning), Z-up; port of src/porting/performer/pfd_flt.c.
// The faces are gathered into meshes by texture, material and mode under each node; the .attr files give the wrap of the textures.
#include "r4/assets/model.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace r4::assets {
namespace {

// the draw type of a face
enum DrawType {
    DRAW_SOLID_CULLED = 0,
    DRAW_SOLID = 1,
    DRAW_WIRE_CLOSED = 2,
    DRAW_WIRE = 3,
    DRAW_LIGHT_POINTS = 8
};

// the light mode of a face (version 13 and later)
// the magnify filters of a .attr that bring in the detail texture of the face
enum MagFilter {
    MAG_ADD_DETAIL = 5,
    MAG_MODULATE_DETAIL = 6
};

enum LightMode {
    LIGHT_FLAT = 0,
    LIGHT_GOURAUD = 1,
    LIGHT_LIT = 2,
    LIGHT_LIT_GOURAUD = 3
};

enum {
    OP_HEADER = 1,
    OP_GROUP = 2,
    OP_DOF = 14,
    OP_OLD_LOD = 3,
    OP_OBJECT = 4,
    OP_FACE = 5,
    OP_OLD_VERTEX = 7,
    OP_OLD_VERTEX_COLOR = 8,
    OP_OLD_VERTEX_NORMAL = 9,
    OP_PUSH = 10,
    OP_POP = 11,
    OP_PUSH_SUBFACE = 19,
    OP_POP_SUBFACE = 20,
    OP_COLOR_PALETTE = 32,
    OP_MATRIX = 49,
    OP_EXTREF = 63,
    OP_SWITCH = 96,
    OP_TEXTURE = 64,
    OP_MATERIAL_TABLE = 66,
    OP_VERTEX_PALETTE = 67,
    OP_VERTEX_C = 68,
    OP_VERTEX_CN = 69,
    OP_VERTEX_CNT = 70,
    OP_VERTEX_CT = 71,
    OP_VERTEX_LIST = 72,
    OP_LOD = 73,
    OP_COMMENT = 31,
    OP_LONG_ID = 33,
    OP_EYEPOINT_PALETTE = 83,
    OP_MATERIAL = 113
};

unsigned be16(const unsigned char *p) {
    return (unsigned)p[0] << 8 | p[1];
}
int sbe16(const unsigned char *p) {
    return (short)be16(p);
}
uint32_t be32(const unsigned char *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
int32_t sbe32(const unsigned char *p) {
    return (int32_t)be32(p);
}
float bef(const unsigned char *p) {
    uint32_t u = be32(p);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
double bed(const unsigned char *p) {
    uint64_t u = 0;
    for (int i = 0; i < 8; i++) {
        u = u << 8 | p[i];
    }
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}

struct FVertex {
    double xyz[3] = {0, 0, 0};
    Vec3 nrm;
    Vec2 uv;
    Vec4 color{1, 1, 1, 1};
    bool hasNrm = false;
    bool hasUV = false;
    bool hasColor = false;
};

struct FMaterial {
    Vec3 amb;
    Vec3 dif;
    Vec3 spec;
    Vec3 emis;
    float shininess = 0;
    float alpha = 1;
};

struct Face {
    Vec4 color{1, 1, 1, 1};
    int texture = -1;
    int detail = -1; // the detail texture
    int material = -1;
    int drawtype = 0;
    int templ = 0;
    int lightmode = 0;
    int subface = 0;
    std::vector<FVertex> v;
    std::string comment; // a point of a route: its *PF comment
};

// a *PF comment: its words, KEY= value or a flag, in upper case
std::map<std::string, std::string> pfWords(const std::string &text) {
    std::map<std::string, std::string> w;
    if (text.compare(0, 3, "*PF") != 0) {
        return w;
    }
    std::istringstream in(text.substr(3));
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        auto trim = [](std::string s) {
            const size_t a = s.find_first_not_of(" \t\r");
            const size_t b = s.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
        };
        std::string key = trim(line.substr(0, eq));
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
            return (char)std::toupper(c);
        });
        if (!key.empty()) {
            w[key] = eq == std::string::npos ? std::string("1") : trim(line.substr(eq + 1));
        }
    }
    return w;
}

// meters a second in one unit of the *PF speeds
double speedUnit(const std::string &units) {
    std::string u = units;
    std::transform(u.begin(), u.end(), u.begin(), [](unsigned char c) {
        return (char)std::toupper(c);
    });
    if (u == "KTS" || u == "KNOTS" || u == "KT") {
        return 1852.0 / 3600.0;
    }
    if (u == "KPH" || u == "KMH" || u == "KM/H") {
        return 1000.0 / 3600.0;
    }
    if (u == "MPS" || u == "M/S") {
        return 1;
    }
    if (u == "FPS" || u == "FT/S") {
        return 0.3048;
    }
    return 1609.344 / 3600.0; // MPH
}

struct Batch {
    int texture;
    int material;
    int drawtype;
    bool transp;
    int decal; // the level of the subface, 0 none
    bool alphatex;
    bool vcolors;
    Vec4 color;
    Mesh mesh;
    int detail = -1;
};

struct File;

struct Shared {
    Model &model;
    int files = 0;                     // the files read: the first one gives the views
    std::string root;                  // the folder of the first file: the root of the database
    std::map<std::string, int> refs;   // external file -> node index
    std::map<std::string, int> images; // image path -> index
    std::set<int> blendImages;         // the images of the BLEND environment
    std::map<int, int> detailModes;    // the images magnified with a detail texture: MAG_ADD_DETAIL or MAG_MODULATE_DETAIL
    int depth = 0;
    explicit Shared(Model &m) : model(m) {
    }
};

// as given, then by its base name, next to the file and on the search paths
std::string findFile(const std::string &dir, const std::string &name) {
    return findAsset(dir, name);
}

int loadFile(Shared &sh, const std::string &path, std::string *error);

struct File {
    Shared &sh;
    Model &model;
    std::string dir;
    int version = 0;
    double unit = 1;
    double metersPerUnit = 1; // the units of the coordinates of the header
    bool topFile = false;
    std::map<int, int> parentOf; // node -> its parent in this file
    std::map<int, int> routeOf;  // node -> the route it is in (index in model.routes)
    // an animated group: its node, the fields of version 15.8 (the count of the loops, 0: always; the time of a loop and of
    // the last frame, 0: not given), swing, backward
    struct Anim {
        int node = -1;
        int loops = 0;
        float loopTime = 0;
        float lastTime = 0;
        bool swing = false;
        bool backward = false;
    };
    std::vector<Anim> anims;
    // the objects of the zones (*PF ZONE_ABOX, ZONE_GBOX): their faces make the volume of the zone, not a mesh
    struct ZoneObject {
        bool general = false; // GBOX: the planes of the faces; ABOX: a box along the axes of the group
        bool switchOn = true;
        std::vector<std::vector<Vec3>> faces; // in the space of the object
    };
    std::map<int, ZoneObject> zoneOf;
    std::string speedUnits = "MPH";
    std::vector<Vec4> palette;
    bool oldPalette = false;
    std::vector<FMaterial> materials = std::vector<FMaterial>(256);
    int nmaterials = 0;
    std::map<int, int> textures; // index -> image
    // the last file name of the file: a name of the .cflt starts with n slashes for its n first characters

    // the names of the .cflt (the compressed OpenFlight of the SGI demos) are compressed by their beginning: "////texture/a.rgb"
    // after "/db/model.flt" is "/db/texture/a.rgb". One slash is a path from the root, as in a .flt
    // .cflt: n slashes (n of 2 or more) stand for the path of the database on its machine ("/DATABASE/macau/", n its length):
    // the rest of the name is in the folder of the first file
    std::string expandName(const std::string &name) const {
        size_t n = 0;
        while (n < name.size() && name[n] == '/') {
            n++;
        }
        return n >= 2 ? sh.root + name.substr(n) : name;
    }
    std::map<int, bool> alphatex;
    std::vector<int> vindex;
    long vpalStart = -1;
    long vpalLen = 0;
    std::vector<FVertex> verts;
    std::map<int, std::vector<Batch>> batches;
    std::map<int, std::vector<std::tuple<Vec3, Batch, bool>>> billboards;

    File(Shared &s) : sh(s), model(s.model) {
    }

    Vec4 indexColor(unsigned c) const {
        int base;
        float in;
        if (oldPalette && c >= 4096) {
            base = 32 + (int)(c - 4096);
            in = 1;
        } else {
            base = (int)(c / 128);
            in = (c % 128) / 127.0f;
        }
        if (base >= (int)palette.size()) {
            return {1, 1, 1, 1};
        }
        const Vec4 &p = palette[base];
        return {p.x * in, p.y * in, p.z * in, 1};
    }
    // the color index of a face or a vertex: from version 15.1, a 32-bit word at the offset at (the 16-bit word at the
    // offset old is then the color name); before, the 16-bit word at old
    unsigned colorIndex(const unsigned char *r, int len, int at, int old) const {
        if (version >= 1510 && len >= at + 4 && be32(r + at) != 0xffffffffu) {
            return be32(r + at);
        }
        return be16(r + old);
    }
    static Vec4 packed(const unsigned char *p) {
        return {p[3] / 255.0f, p[2] / 255.0f, p[1] / 255.0f, 1};
    }

    void paletteVertex(int op, const unsigned char *r, int len) {
        FVertex v;
        int flags = sbe16(r + 6);
        for (int k = 0; k < 3; k++) {
            v.xyz[k] = bed(r + 8 + 8 * k);
        }
        if (op == OP_VERTEX_CN || op == OP_VERTEX_CNT) {
            v.nrm = {bef(r + 32), bef(r + 36), bef(r + 40)};
            v.hasNrm = true;
        }
        if (op == OP_VERTEX_CNT) {
            v.uv = {bef(r + 44), bef(r + 48)};
            v.hasUV = true;
        } else if (op == OP_VERTEX_CT) {
            v.uv = {bef(r + 32), bef(r + 36)};
            v.hasUV = true;
        }
        if (!(flags & 0x2000)) {
            int pc = op == OP_VERTEX_C ? 32 : op == OP_VERTEX_CN ? 44 : op == OP_VERTEX_CNT ? 52 : 40;
            v.color = (flags & 0x1000) ? packed(r + pc) : indexColor(colorIndex(r, len, pc + 4, 4));
            v.hasColor = true;
        }
        verts.push_back(v);
    }

    void oldVertex(Face &fc, int op, const unsigned char *r, int len) {
        FVertex v;
        for (int k = 0; k < 3; k++) {
            v.xyz[k] = sbe32(r + 4 + 4 * k) * unit;
        }
        if (op == OP_OLD_VERTEX && len >= 24) {
            v.uv = {bef(r + 16), bef(r + 20)};
            v.hasUV = true;
        } else if (op == OP_OLD_VERTEX_NORMAL) {
            v.nrm = Vec3{(float)(sbe32(r + 16) / 1073741824.0), (float)(sbe32(r + 20) / 1073741824.0), (float)(sbe32(r + 24) / 1073741824.0)};
            v.hasNrm = true;
            if (len >= 40) {
                v.uv = {bef(r + 32), bef(r + 36)};
                v.hasUV = true;
            }
        } else if (op == OP_OLD_VERTEX_COLOR && len >= 28) {
            v.uv = {bef(r + 20), bef(r + 24)};
            v.hasUV = true;
        }
        fc.v.push_back(v);
    }

    static uint32_t pack(Vec4 c) {
        auto b = [](float x) {
            return (uint32_t)(std::fmin(std::fmax(x, 0.0f), 1.0f) * 255 + 0.5f);
        };
        return b(c.x) | b(c.y) << 8 | b(c.z) << 16 | b(c.w) << 24;
    }

    void addFace(int owner, Face &fc) {
        int need = fc.drawtype >= DRAW_LIGHT_POINTS ? 1 : fc.drawtype >= DRAW_WIRE_CLOSED ? 2 : 3;
        int n = (int)fc.v.size();
        if (n < need) {
            return;
        }
        const FMaterial *m = fc.material >= 0 && fc.material < nmaterials ? &materials[fc.material] : nullptr;
        bool points = fc.drawtype >= DRAW_LIGHT_POINTS;
        bool lines = !points && (fc.drawtype == DRAW_WIRE_CLOSED || fc.drawtype == DRAW_WIRE || n < 3);
        bool alpha = fc.texture >= 0 && alphatex.count(fc.texture) && alphatex[fc.texture];
        bool transp = fc.color.w < 1 || fc.templ == 1 || fc.templ == 2 || fc.templ == 4 || (m && m->alpha < 1);
        bool billboard = fc.templ == 2 || fc.templ == 4;
        int decal = fc.subface;
        int drawtype = points ? DRAW_LIGHT_POINTS : lines ? DRAW_WIRE_CLOSED : fc.drawtype;
        Vec3 fn;
        double center[3] = {0, 0, 0};
        for (int i = 0; i < n; i++) {
            const double *a = fc.v[i].xyz;
            const double *c = fc.v[(i + 1) % n].xyz;
            fn.x += (float)((a[1] - c[1]) * (a[2] + c[2]));
            fn.y += (float)((a[2] - c[2]) * (a[0] + c[0]));
            fn.z += (float)((a[0] - c[0]) * (a[1] + c[1]));
            for (int k = 0; k < 3; k++) {
                center[k] += a[k] / n;
            }
        }
        fn = normalize(fn);
        bool vcolors = m && (fc.lightmode == LIGHT_GOURAUD || fc.lightmode == LIGHT_LIT_GOURAUD) && fc.v[0].hasColor;
        Batch local{fc.texture, m ? fc.material : -1, drawtype, transp, decal, alpha, vcolors, fc.color, Mesh(), fc.detail};
        Batch *b = nullptr;
        if (billboard) {
            b = &local;
        } else {
            for (Batch &c : batches[owner]) {
                if (c.texture == fc.texture && c.detail == fc.detail && c.material == local.material && c.drawtype == drawtype && c.transp == transp && c.decal == decal && c.alphatex == alpha && c.vcolors == vcolors && (!m || vcolors || (c.color.x == fc.color.x && c.color.y == fc.color.y && c.color.z == fc.color.z && c.color.w == fc.color.w))) {
                    b = &c;
                    break;
                }
            }
            if (!b) {
                batches[owner].push_back(local);
                b = &batches[owner].back();
            }
        }
        Mesh &mesh = b->mesh;
        mesh.primitive = points ? Primitive::POINTS : lines ? Primitive::LINES : Primitive::TRIANGLES;
        double off[3] = {0, 0, 0};
        if (billboard) {
            for (int k = 0; k < 3; k++) {
                off[k] = center[k];
            }
        }
        auto vertex = [&](const FVertex &v, Vec3 nrm, Vec4 col) {
            Vertex o;
            o.position = {(float)(v.xyz[0] - off[0]), (float)(v.xyz[1] - off[1]), (float)(v.xyz[2] - off[2])};
            o.normal = nrm;
            o.uv = v.uv;
            o.color = pack(col);
            mesh.indices.push_back((uint32_t)mesh.vertices.size());
            mesh.vertices.push_back(o);
        };
        if (lines) {
            for (int i = 0; i < n; i++) {
                if (fc.drawtype == DRAW_WIRE && i == n - 1) {
                    break;
                }
                vertex(fc.v[i], fn, fc.color);
                vertex(fc.v[(i + 1) % n], fn, fc.color);
            }
        } else {
            int nt = points ? n : 3 * (n - 2);
            for (int t = 0; t < nt; t++) {
                int vi = points ? t : t % 3 == 0 ? 0 : t / 3 + t % 3;
                const FVertex &v = fc.v[vi];
                Vec3 nrm = (fc.lightmode >= LIGHT_LIT || version < 13) && v.hasNrm ? v.nrm : fn;
                Vec4 col = (fc.lightmode == LIGHT_GOURAUD || fc.lightmode == LIGHT_LIT_GOURAUD) && v.hasColor ? v.color : fc.color;
                if (vcolors) {
                    col = {col.x * m->dif.x, col.y * m->dif.y, col.z * m->dif.z, col.w};
                }
                vertex(v, nrm, col);
            }
        }
        if (billboard) {
            billboards[owner].push_back({Vec3{(float)center[0], (float)center[1], (float)center[2]}, local, fc.templ == 4});
        }
    }

    int material(const Batch &b) {
        Material mat;
        mat.textureModulatesEmission = true; // OpenGL 1
        const FMaterial *m = b.material >= 0 ? &materials[b.material] : nullptr;
        if (m) {
            mat.name = "material " + std::to_string(b.material);
            mat.shading = Shading::PHONG;
            if (b.vcolors) {
                mat.ambient = {1, 1, 1};
                mat.diffuse = {1, 1, 1, m->alpha * b.color.w};
                mat.vertexColors = true;
            } else {
                mat.ambient = {m->amb.x * b.color.x, m->amb.y * b.color.y, m->amb.z * b.color.z};
                mat.diffuse = {m->dif.x * b.color.x, m->dif.y * b.color.y, m->dif.z * b.color.z, m->alpha * b.color.w};
            }
            mat.specular = m->spec;
            mat.emissive = m->emis;
            mat.shininess = m->shininess;
        } else {
            mat.name = "unlit";
            mat.shading = Shading::UNLIT;
            mat.diffuse = {1, 1, 1, 1};
            mat.vertexColors = true;
        }
        auto t = textures.find(b.texture);
        if (t != textures.end()) {
            mat.diffuseImage = t->second;
            mat.textureBlend = sh.blendImages.count(t->second) > 0;
            auto d = textures.find(b.detail);
            auto mode = sh.detailModes.find(t->second);
            if (d != textures.end() && mode != sh.detailModes.end()) {
                mat.detailImage = d->second;
                mat.detailModulate = mode->second == MAG_MODULATE_DETAIL;
            }
        }
        mat.doubleSided = !(b.drawtype == DRAW_SOLID_CULLED && !b.decal);
        mat.decal = b.decal > 0;
        mat.decalLevel = std::max(b.decal, 1);
        if (b.alphatex) {
            mat.alpha = AlphaMode::MASK;
            mat.alphaCutoff = 0.5f;
        }
        if (b.transp) {
            // as the loaders of Performer (PFTR_FAST and an alpha function GREATER 0): the blend writes the depth, the texels of
            // alpha 0 are dropped; a far face drawn after a near one does not paint over it
            mat.alpha = AlphaMode::BLEND;
            mat.blendDepthWrite = true;
            mat.alphaTest = 0.5f / 255;
        }
        int index = (int)model.materials.size();
        model.materials.push_back(mat);
        return index;
    }

    void build() {
        std::map<std::tuple<int, int, int, int, bool, int, bool, bool, float, float, float, float>, int> mats;
        auto materialOf = [&](const Batch &b) {
            auto key = std::make_tuple(b.texture, b.detail, b.material, b.drawtype, b.transp, b.decal, b.alphatex, b.vcolors, b.color.x, b.color.y, b.color.z, b.color.w);
            auto it = mats.find(key);
            if (it != mats.end()) {
                return it->second;
            }
            return mats[key] = material(b);
        };
        for (auto &[owner, list] : batches) {
            for (Batch &b : list) {
                if (b.mesh.indices.empty()) {
                    continue;
                }
                b.mesh.material = materialOf(b);
                b.mesh.computeBounds();
                model.nodes[owner].meshes.push_back((int)model.meshes.size());
                model.meshes.push_back(std::move(b.mesh));
            }
        }
        for (auto &[owner, list] : billboards) {
            for (auto &[center, b, point] : list) {
                b.mesh.material = materialOf(b);
                b.mesh.computeBounds();
                Node n;
                n.name = "billboard";
                n.kind = NodeKind::BILLBOARD;
                n.billboardPoint = point;
                n.local = translate(center);
                n.meshes.push_back((int)model.meshes.size());
                model.meshes.push_back(std::move(b.mesh));
                int ni = (int)model.nodes.size();
                model.nodes.push_back(n);
                model.nodes[owner].children.push_back(ni);
            }
        }
    }

    // the animated groups play their children in turn: a frame is the time of a loop divided by the count of frames, else
    // 1/30 s (the frame of Performer); backward: the children in the opposite order. The faces of the group itself are a
    // first frame.
    void timeAnims() {
        for (const Anim &a : anims) {
            if (!model.nodes[a.node].meshes.empty()) {
                Node g;
                g.meshes = std::move(model.nodes[a.node].meshes);
                model.nodes[a.node].meshes.clear();
                model.nodes[a.node].children.insert(model.nodes[a.node].children.begin(), (int)model.nodes.size());
                model.nodes.push_back(g);
            }
            Node &n = model.nodes[a.node];
            const int count = (int)n.children.size();
            if (count == 0) {
                continue;
            }
            if (a.backward) {
                std::reverse(n.children.begin(), n.children.end());
            }
            n.seqTimes.assign(count, a.loopTime > 0 ? a.loopTime / count : 1.0f / 30);
            if (a.lastTime > 0) {
                n.seqTimes.back() = a.lastTime;
            }
            n.seqSwing = a.swing;
            n.seqLoops = a.loops;
        }
    }

    // the filters at 28 (minify) and 32 (magnify): 0 the point, 5 and 6 with a detail texture; the wrap of u at 40 and of v at
    // 44: 0 repeat, 1 clamp, 3 the method at 36; the environment at 60: 1 BLEND
    struct Attr {
        bool blend = false;
        int mag = 1;
    };
    static Attr readAttr(Image &img, const std::string &path) {
        Attr at;
        FILE *fp = std::fopen((path + ".attr").c_str(), "rb");
        if (!fp) {
            return at;
        }
        unsigned char a[64];
        if (std::fread(a, 1, sizeof a, fp) == sizeof a) {
            img.nearestMin = sbe32(a + 28) == 0;
            at.mag = sbe32(a + 32);
            img.nearestMag = at.mag == 0;
            at.blend = sbe32(a + 60) == 1;
            int method = sbe32(a + 36);
            for (int k = 0; k < 2; k++) {
                int w = sbe32(a + 40 + 4 * k);
                if (w == 3) {
                    w = method;
                }
                (k ? img.clampT : img.clampS) = w == 1;
            }
        }
        std::fclose(fp);
        return at;
    }

    void loadTexture(const unsigned char *r, int len) {
        // 200 characters from version 13, but some version 13 files keep the 80 of the older records (96 bytes)
        int namelen = version >= 13 && len >= 208 ? 200 : 80;
        if (len < namelen + 8) {
            return;
        }
        std::string name((const char *)r + 4, (size_t)std::min(namelen, 255));
        name = name.c_str();
        // any index: the palette can skip numbers (smart_hog of Monterey: 0, then 2048 to 2079); the textures are in a map
        int idx = sbe32(r + 4 + namelen);
        if (idx < 0) {
            return;
        }
        name = expandName(name);
        std::string path = findFile(dir, name);
        if (path.empty()) {
            std::fprintf(stderr, "r4: flt: texture %s not found\n", name.c_str());
            return;
        }
        auto it = sh.images.find(path);
        int image;
        if (it != sh.images.end()) {
            image = it->second;
        } else {
            Image img;
            std::string err;
            image = -1;
            if (loadImage(path, img, &err)) {
                image = (int)model.images.size();
                const Attr at = readAttr(img, path);
                if (at.blend) {
                    sh.blendImages.insert(image);
                }
                if (at.mag == MAG_ADD_DETAIL || at.mag == MAG_MODULATE_DETAIL) {
                    sh.detailModes[image] = at.mag;
                }
                model.images.push_back(std::move(img));
            } else {
                std::fprintf(stderr, "r4: flt: %s\n", err.c_str());
            }
            sh.images[path] = image;
        }
        if (image < 0) {
            return;
        }
        textures[idx] = image;
        size_t dot = name.find_last_of('.');
        std::string ext = dot == std::string::npos ? "" : name.substr(dot);
        int comps = model.images[image].channels;
        alphatex[idx] = comps == 2 || comps == 4 || ext == ".rgba" || ext == ".inta";
    }

    int newNode(const std::string &name, int parent) {
        Node n;
        n.name = name;
        int i = (int)model.nodes.size();
        model.nodes.push_back(n);
        if (parent >= 0) {
            model.nodes[parent].children.push_back(i);
            parentOf[i] = parent;
            auto r = routeOf.find(parent);
            if (r != routeOf.end()) {
                routeOf[i] = r->second;
            }
        }
        return i;
    }

    // a *PF comment of a node: ROUTE (HOST_START) makes a route of it, HOST_RT: the eye travels the route it is in
    void nodeComment(int n, const std::string &text) {
        const auto w = pfWords(text);
        if (w.count("NO_COLL")) {
            model.nodes[n].isectMask &= ~ISECT_SOLID;
        }
        if (w.count("ZONE_ABOX") || w.count("ZONE_GBOX")) {
            ZoneObject &z = zoneOf[n];
            z.general = w.count("ZONE_GBOX") > 0;
            z.switchOn = w.count("SWITCH_OFF") == 0;
            model.nodes[n].isectMask = 0;
        }
        if (w.count("ROUTE")) {
            Route r;
            r.name = model.nodes[n].name;
            r.node = n;
            r.start = w.count("HOST_START") > 0;
            if (w.count("SMOOTH_TIME")) {
                r.smoothTime = (float)std::atof(w.at("SMOOTH_TIME").c_str());
            }
            routeOf[n] = (int)model.routes.size();
            model.routes.push_back(r);
        }
        auto r = routeOf.find(n);
        if (r != routeOf.end() && (w.count("HOST_RT") || w.count("HOST_START"))) {
            model.routes[r->second].host = true;
            model.routes[r->second].start = model.routes[r->second].start || w.count("HOST_START") > 0;
        }
    }

    // the zones: the volume of each zone object in the space of its group (its parent). An ABOX turned by the matrix of its object
    // becomes a GBOX, as the loader of Intersim does.
    void makeZones() {
        for (const auto &[object, zo] : zoneOf) {
            auto p = parentOf.find(object);
            if (p == parentOf.end() || zo.faces.empty()) {
                continue;
            }
            const Mat4 &m = model.nodes[object].local;
            const bool turned = std::fabs(m[0][1]) + std::fabs(m[0][2]) + std::fabs(m[1][0]) + std::fabs(m[1][2]) + std::fabs(m[2][0]) + std::fabs(m[2][1]) > 1e-6f;
            Zone z;
            z.node = p->second;
            z.switchOn = zo.switchOn;
            Vec3 lo(1e30f), hi(-1e30f), sum(0.0f);
            int count = 0;
            std::vector<std::vector<Vec3>> faces;
            for (const auto &f : zo.faces) {
                faces.emplace_back();
                for (const Vec3 &v : f) {
                    const Vec3 q = transformPoint(m, v);
                    faces.back().push_back(q);
                    lo = min(lo, q);
                    hi = max(hi, q);
                    sum += q;
                    count++;
                }
            }
            if (!zo.general && !turned) {
                z.planes = {{1, 0, 0, -hi.x}, {-1, 0, 0, lo.x}, {0, 1, 0, -hi.y}, {0, -1, 0, lo.y}, {0, 0, 1, -hi.z}, {0, 0, -1, lo.z}};
            } else {
                // the plane of each face, turned out of the volume (its center inside)
                const Vec3 center = sum / (float)std::max(count, 1);
                for (const auto &f : faces) {
                    Vec3 n(0.0f);
                    for (size_t i = 0; i < f.size(); i++) {
                        const Vec3 &u = f[i];
                        const Vec3 &w = f[(i + 1) % f.size()];
                        n += Vec3((u.y - w.y) * (u.z + w.z), (u.z - w.z) * (u.x + w.x), (u.x - w.x) * (u.y + w.y));
                    }
                    if (f.size() < 3 || length(n) < 1e-12f) {
                        continue;
                    }
                    n = normalize(n);
                    float d = -dot(n, f[0]);
                    if (dot(n, center) + d > 0) {
                        n = -n;
                        d = -d;
                    }
                    z.planes.push_back(Vec4(n, d));
                }
            }
            model.zones.push_back(z);
        }
    }

    // a face of one vertex in a route: a point, in the space of the route, with the speed, the pitch and the roll of its comment
    // (those of the point before when it gives none)
    void routePoint(int owner, const Face &fc) {
        Route &route = model.routes[routeOf[owner]];
        Mat4 m(1.0f);
        for (int n = owner; n != route.node && n >= 0;) {
            m = model.nodes[n].local * m;
            auto p = parentOf.find(n);
            n = p == parentOf.end() ? -1 : p->second;
        }
        RoutePoint pt;
        if (!route.points.empty()) {
            pt = route.points.back();
            pt.straight = false;
        }
        pt.position = transformPoint(m, {(float)fc.v[0].xyz[0], (float)fc.v[0].xyz[1], (float)fc.v[0].xyz[2]});
        const auto w = pfWords(fc.comment);
        auto number = [&](const char *key, float &out, double k) {
            auto it = w.find(key);
            if (it != w.end()) {
                out = (float)(std::atof(it->second.c_str()) * k);
            }
        };
        if (w.count("UNITS")) {
            speedUnits = w.at("UNITS");
        }
        number("SPEED", pt.speed, speedUnit(speedUnits) / metersPerUnit);
        number("P", pt.pitch, 1);
        number("R", pt.roll, 1);
        pt.straight = w.count("STR") && w.at("STR") != "0";
        pt.wait = 0;
        number("WAIT", pt.wait, 1);
        route.points.push_back(pt);
    }

    // the eyepoints of OpenFlight 14: 10 records of 272 bytes after 8, the valid ones are views
    void eyepoints(const unsigned char *r, int len) {
        if (!topFile || version < 1400 || version >= 1500) {
            return;
        }
        for (int k = 0; k < 10 && 8 + 272 * (k + 1) <= len; k++) {
            const unsigned char *e = r + 8 + 272 * k;
            if (sbe32(e + 220) != 1) {
                continue;
            }
            View v;
            v.name = "View " + std::to_string(k + 1);
            v.eye = Vec3(bef(e + 180), bef(e + 184), bef(e + 188)) * (float)metersPerUnit;
            v.heading = -bef(e + 32);
            v.pitch = std::clamp(-bef(e + 28), -89.0f, 89.0f);
            v.fov = bef(e + 100);
            model.views.push_back(v);
        }
    }

    // -1 on error
    int read(const std::vector<unsigned char> &data, const std::string &path) {
        size_t sl = path.find_last_of("/\\");
        dir = sl == std::string::npos ? std::string() : path.substr(0, sl + 1);
        if (sh.files == 0) {
            sh.root = dir;
        }
        int root = newNode(path, -1);
        topFile = sh.files++ == 0;
        struct Level {
            int container;
            Face face;
        };
        std::vector<Level> stack{{root, Face()}};
        int last = root;
        int lastParent = -1;
        int lastChild = -1;
        int subface = 0;
        bool lastFace = false;
        Face face;
        long size = (long)data.size();
        for (long pos = 0; pos + 4 <= size;) {
            const unsigned char *r = &data[pos];
            int op = (int)be16(r);
            int len = (int)be16(r + 2);
            if (len < 4 || pos + len > size) {
                break;
            }
            int parent = stack.back().container;
            switch (op) {
            case OP_HEADER:
                if (len >= 64) {
                    int mult = sbe16(r + 60);
                    version = sbe32(r + 12);
                    unit = mult > 0 ? mult : mult < 0 ? 1.0 / -mult : 1;
                    static const double meters[9] = {1, 1000, 1, 1, 0.3048, 0.0254, 1, 1, 1852};
                    metersPerUnit = r[62] < 9 ? meters[r[62]] : 1;
                }
                break;
            case OP_COLOR_PALETTE:
                palette.clear();
                // packed colors from version 13 (512 or 1024: 2180 or 4228 bytes), but some version 13 files keep the older
                // palette of 16-bit colors (532 bytes)
                if (version >= 13 && len >= 132 + 4 * 512) {
                    for (int k = 0; k < std::min((len - 132) / 4, 1024); k++) {
                        palette.push_back(packed(r + 132 + 4 * k));
                    }
                } else {
                    oldPalette = true;
                    for (int k = 0; k < std::min((len - 4) / 6, 1024); k++) {
                        palette.push_back({be16(r + 4 + 6 * k) / 255.0f, be16(r + 6 + 6 * k) / 255.0f, be16(r + 8 + 6 * k) / 255.0f, 1});
                    }
                }
                break;
            case OP_MATERIAL_TABLE:
                nmaterials = std::min((len - 4) / 184, 256);
                for (int k = 0; k < nmaterials; k++) {
                    const unsigned char *e = r + 4 + 184 * k;
                    FMaterial &m = materials[k];
                    m.amb = {bef(e), bef(e + 4), bef(e + 8)};
                    m.dif = {bef(e + 12), bef(e + 16), bef(e + 20)};
                    m.spec = {bef(e + 24), bef(e + 28), bef(e + 32)};
                    m.emis = {bef(e + 36), bef(e + 40), bef(e + 44)};
                    m.shininess = bef(e + 48);
                    m.alpha = bef(e + 52);
                    if (m.alpha <= 0) {
                        m.alpha = 1;
                    }
                }
                break;
            case OP_MATERIAL:
                if (len >= 84) {
                    int idx = sbe32(r + 4);
                    if (idx >= 0 && idx < 256) {
                        FMaterial &m = materials[idx];
                        m.amb = {bef(r + 24), bef(r + 28), bef(r + 32)};
                        m.dif = {bef(r + 36), bef(r + 40), bef(r + 44)};
                        m.spec = {bef(r + 48), bef(r + 52), bef(r + 56)};
                        m.emis = {bef(r + 60), bef(r + 64), bef(r + 68)};
                        m.shininess = bef(r + 72);
                        m.alpha = bef(r + 76);
                        if (m.alpha <= 0) {
                            m.alpha = 1;
                        }
                        nmaterials = std::max(nmaterials, idx + 1);
                    }
                }
                break;
            case OP_TEXTURE:
                loadTexture(r, len);
                break;
            case OP_VERTEX_PALETTE:
                vpalStart = pos;
                vpalLen = len >= 8 ? (long)be32(r + 4) : 0;
                vindex.assign(vpalLen > 0 ? (size_t)(vpalLen / 4 + 1) : 0, -1);
                break;
            case OP_VERTEX_C:
            case OP_VERTEX_CN:
            case OP_VERTEX_CNT:
            case OP_VERTEX_CT:
                if (vpalStart >= 0 && !vindex.empty() && pos - vpalStart < vpalLen) {
                    vindex[(pos - vpalStart) / 4] = (int)verts.size();
                    paletteVertex(op, r, len);
                }
                break;
            case OP_GROUP:
            case OP_OBJECT:
            case OP_DOF:
            case OP_SWITCH:
            case OP_LOD:
            case OP_OLD_LOD:
            case OP_EXTREF: {
                if (parent < 0) {
                    break;
                }
                std::string name;
                if (len >= 12) {
                    name.assign((const char *)r + 4, 8);
                    name = name.c_str();
                }
                int n = newNode(name, parent);
                int child = n;
                if (op == OP_SWITCH && len >= 28) {
                    // the mask shown, the count of the masks, the words of a mask, then the masks
                    Node &sn = model.nodes[n];
                    const int words = sbe32(r + 24);
                    const int count = sbe32(r + 20);
                    if (words > 0 && count > 0 && 28 + 4 * words * count <= len) {
                        sn.kind = NodeKind::SWITCH;
                        sn.switchValue = sbe32(r + 16);
                        sn.switchWords = words;
                        for (int k = 0; k < words * count; k++) {
                            sn.switchMasks.push_back(be32(r + 28 + 4 * k));
                        }
                    }
                }
                // bits 1, 2, 6 of the flags of a group: an animation forward, swing, backward
                if (op == OP_GROUP && len >= 20 && (be32(r + 16) & 0x62000000u)) {
                    const uint32_t flags = be32(r + 16);
                    Anim a;
                    a.node = n;
                    a.swing = (flags & 0x20000000u) != 0;
                    a.backward = (flags & 0x02000000u) && !(flags & 0x40000000u);
                    if (version >= 1580 && len >= 44) {
                        a.loops = sbe32(r + 32);
                        a.loopTime = bef(r + 36);
                        a.lastTime = bef(r + 40);
                    }
                    anims.push_back(a);
                    model.nodes[n].kind = NodeKind::SWITCH;
                    model.nodes[n].switchValue = 0;
                }
                if (op == OP_EXTREF) {
                    // the model that travels a route
                    auto rt = routeOf.find(n);
                    if (rt != routeOf.end() && model.routes[rt->second].vehicle < 0) {
                        model.routes[rt->second].vehicle = n;
                    }
                }
                if (op == OP_LOD || op == OP_OLD_LOD) {
                    double in;
                    double out;
                    Vec3 c;
                    if (op == OP_LOD && len >= 64) {
                        in = bed(r + 16);
                        out = bed(r + 24);
                        c = {(float)bed(r + 40), (float)bed(r + 48), (float)bed(r + 56)};
                    } else {
                        in = sbe32(r + 12) * unit;
                        out = sbe32(r + 16) * unit;
                        c = {(float)(sbe32(r + 28) * unit), (float)(sbe32(r + 32) * unit), (float)(sbe32(r + 36) * unit)};
                    }
                    Node &ln = model.nodes[n];
                    ln.kind = NodeKind::LOD;
                    ln.lodRanges = {(float)out, (float)in};
                    ln.lodCenter = c;
                    ln.hasLodCenter = true;
                    child = newNode("lod child", n);
                } else if (op == OP_EXTREF) {
                    std::string ref((const char *)r + 4, (size_t)std::min(len - 4, 200));
                    ref = ref.c_str();
                    size_t lt = ref.find('<');
                    if (lt != std::string::npos) {
                        ref.erase(lt);
                    }
                    ref = expandName(ref);
                    std::string found = findFile(dir, ref);
                    // a .cflt for a .flt, and the reverse
                    for (const char *a : {".cflt", ".flt"}) {
                        const std::string b = std::string(a) == ".cflt" ? ".flt" : ".cflt";
                        const size_t al = std::strlen(a);
                        if (found.empty() && ref.size() > al && ref.compare(ref.size() - al, al, a) == 0) {
                            found = findFile(dir, ref.substr(0, ref.size() - al) + b);
                        }
                    }
                    if (found.empty()) {
                        std::fprintf(stderr, "r4: flt: %s not found\n", ref.c_str());
                    } else {
                        int sub = loadFile(sh, found, nullptr);
                        if (sub >= 0) {
                            model.nodes[n].children.push_back(sub);
                        }
                    }
                }
                last = n;
                lastParent = parent;
                lastChild = child;
                lastFace = false;
                break;
            }
            case OP_MATRIX:
                if (last >= 0 && lastParent >= 0 && len >= 68) {
                    Mat4 m;
                    float *o = &m[0][0];
                    for (int k = 0; k < 16; k++) {
                        o[k] = bef(r + 4 + 4 * k);
                    }
                    // up to version 13, the translations are in the integer steps of the vertices (the unit multiplier of the
                    // header), as in the loader of Performer: the blimp of the town (version 13, 1/1000) was 12 km long
                    if (version < 14) {
                        for (int k = 0; k < 3; k++) {
                            m[3][k] *= (float)unit;
                        }
                    }
                    model.nodes[last].local = m * model.nodes[last].local;
                }
                break;
            case OP_FACE: {
                face = Face();
                face.subface = subface;
                face.drawtype = len > 18 ? r[18] : 0;
                face.templ = len > 25 ? r[25] : 0;
                face.texture = len >= 30 ? sbe16(r + 28) : -1;
                face.detail = len >= 28 ? sbe16(r + 26) : -1;
                face.material = len >= 32 ? sbe16(r + 30) : -1;
                face.lightmode = len > 48 && version >= 13 ? r[48] : 0;
                uint32_t flags = len >= 48 && version >= 13 ? be32(r + 44) : 0;
                if (flags & 0x40000000u) {
                    face.color = {1, 1, 1, 1};
                } else if ((flags & 0x10000000u) && len >= 60) {
                    face.color = packed(r + 56);
                } else {
                    face.color = indexColor(colorIndex(r, len, 68, 20));
                }
                if (face.texture >= 0 && len > 19 && r[19]) {
                    face.color = {1, 1, 1, 1};
                }
                face.color.w = 1;
                if (version >= 13 && len >= 42) {
                    face.color.w = 1 - be16(r + 40) / 65535.0f;
                }
                lastFace = true;
                break;
            }
            case OP_VERTEX_LIST:
                if (stack.size() > 1 && stack.back().container < 0 && !vindex.empty()) {
                    for (int k = 4; k + 4 <= len; k += 4) {
                        long off = (long)be32(r + k);
                        int vi = off >= 0 && off < vpalLen ? vindex[off / 4] : -1;
                        if (vi >= 0) {
                            stack.back().face.v.push_back(verts[vi]);
                        }
                    }
                }
                break;
            case OP_OLD_VERTEX:
            case OP_OLD_VERTEX_COLOR:
            case OP_OLD_VERTEX_NORMAL:
                if (stack.size() > 1 && stack.back().container < 0) {
                    oldVertex(stack.back().face, op, r, len);
                }
                break;
            case OP_PUSH:
                if (stack.size() < 256) {
                    if (lastFace) {
                        stack.push_back({-1, face});
                        face = Face();
                    } else {
                        stack.push_back({last >= 0 && lastChild >= 0 ? lastChild : parent, Face()});
                    }
                }
                lastFace = false;
                break;
            case OP_POP:
                if (stack.size() > 1) {
                    if (stack.back().container < 0) {
                        int owner = -1;
                        for (size_t d = stack.size() - 1; d-- > 0 && owner < 0;) {
                            owner = stack[d].container;
                        }
                        Face &fc = stack.back().face;
                        auto zone = owner >= 0 ? zoneOf.find(owner) : zoneOf.end();
                        if (zone != zoneOf.end()) {
                            std::vector<Vec3> poly;
                            for (const FVertex &v : fc.v) {
                                poly.push_back(Vec3((float)v.xyz[0], (float)v.xyz[1], (float)v.xyz[2]));
                            }
                            zone->second.faces.push_back(poly);
                        } else if (owner >= 0 && fc.v.size() == 1 && routeOf.count(owner)) {
                            routePoint(owner, fc);
                        } else if (owner >= 0) {
                            addFace(owner, fc);
                        }
                    }
                    stack.pop_back();
                }
                lastFace = false;
                break;
            case OP_COMMENT: {
                std::string text((const char *)r + 4, (size_t)(len - 4));
                text = text.c_str();
                if (lastFace) {
                    face.comment = text;
                } else if (last >= 0) {
                    nodeComment(last, text);
                }
                break;
            }
            case OP_LONG_ID:
                if (last >= 0 && !lastFace && len > 4) {
                    std::string id((const char *)r + 4, (size_t)(len - 4));
                    id = id.c_str();
                    if (!id.empty()) {
                        model.nodes[last].name = id;
                        auto rt = routeOf.find(last);
                        if (rt != routeOf.end() && model.routes[rt->second].node == last) {
                            model.routes[rt->second].name = id;
                        }
                    }
                }
                break;
            case OP_EYEPOINT_PALETTE:
                eyepoints(r, len);
                break;
            case OP_PUSH_SUBFACE:
                subface++;
                break;
            case OP_POP_SUBFACE:
                if (subface > 0) {
                    subface--;
                }
                break;
            }
            pos += len;
        }
        build();
        timeAnims();
        makeZones();
        // the units of the file (feet, inches, kilometers...) to meters, as the loader of Performer: an Esprit of 14 feet is 4.3 m
        if (metersPerUnit != 1) {
            const float k = (float)metersPerUnit;
            model.nodes[root].local = scale({k, k, k}) * model.nodes[root].local;
        }
        return root;
    }
};

int loadFile(Shared &sh, const std::string &path, std::string *error) {
    auto it = sh.refs.find(path);
    if (it != sh.refs.end()) {
        return it->second;
    }
    if (sh.depth > 16) {
        return -1;
    }
    FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) {
        if (error) {
            *error = "cannot read " + path;
        }
        return -1;
    }
    std::vector<unsigned char> data;
    unsigned char chunk[65536];
    size_t n;
    while ((n = std::fread(chunk, 1, sizeof chunk, fp)) > 0) {
        data.insert(data.end(), chunk, chunk + n);
    }
    std::fclose(fp);
    if (data.size() < 4 || be16(data.data()) != OP_HEADER) {
        if (error) {
            *error = path + ": not an OpenFlight file";
        }
        return -1;
    }
    sh.depth++;
    File f(sh);
    int root = f.read(data, path);
    sh.depth--;
    sh.refs[path] = root;
    return root;
}

} // namespace

std::shared_ptr<Model> loadFLT(const std::string &path, std::string *error) {
    auto model = std::make_shared<Model>();
    model->source = path;
    Node top;
    top.name = path;
    model->nodes.push_back(top);
    Shared sh(*model);
    int root = loadFile(sh, path, error);
    if (root < 0) {
        return nullptr;
    }
    model->nodes[0].children.push_back(root);
    // the templates of the modeler (a group "templat...": the drawings of the model around it) are not shown
    for (Node &n : model->nodes) {
        auto &ch = n.children;
        ch.erase(std::remove_if(ch.begin(), ch.end(),
                                [&](int c) {
                                    std::string name = c >= 0 && c < (int)model->nodes.size() ? model->nodes[c].name : "";
                                    for (char &k : name) {
                                        k = (char)std::tolower((unsigned char)k);
                                    }
                                    return name.compare(0, 7, "templat") == 0;
                                }),
                 ch.end());
    }
    // the routes: from their space to the model; closed when the last point is the first
    std::vector<int> parent(model->nodes.size(), -1);
    for (size_t i = 0; i < model->nodes.size(); i++) {
        for (int c : model->nodes[i].children) {
            if (c >= 0 && c < (int)parent.size() && parent[c] < 0) {
                parent[c] = (int)i;
            }
        }
    }
    for (Route &r : model->routes) {
        // only the eye can travel a route without a model
        r.host = r.host || r.vehicle < 0;
        r.toModel = Mat4(1.0f);
        for (int n = r.node; n >= 0; n = parent[n]) {
            r.toModel = model->nodes[n].local * r.toModel;
        }
        if (r.points.size() > 2 && length(r.points.front().position - r.points.back().position) < 1e-3f * (1 + length(r.points.front().position))) {
            r.points.pop_back();
            r.closed = true;
        }
    }
    for (Zone &z : model->zones) {
        z.toModel = Mat4(1.0f);
        for (int n = z.node; n >= 0; n = parent[n]) {
            z.toModel = model->nodes[n].local * z.toModel;
        }
    }
    if (model->meshes.empty()) {
        if (error) {
            *error = path + ": nothing to draw";
        }
        return nullptr;
    }
    return model;
}

} // namespace r4::assets
