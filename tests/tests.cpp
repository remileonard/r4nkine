// tests.cpp - the tests of R4nkine that need no GPU. Usage: r4_tests <the tests/data folder>
#include "r4/assets/model.h"
#include "r4/assets/upscale.h"
#include "r4/axes.h"
#include "r4/render/orbit.h"
#include "r4/math.h"
#include "r4/raster/raster.h"
#include "r4/render/renderer.h"
#include "r4/render/camera_path.h"
#include "r4/render/viewer.h"
#include "r4/scene/fixed_step.h"
#include "r4/scene/isect.h"
#include "r4/scene/node.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

using namespace r4;

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        checks++;                                                                         \
        if (!(cond)) {                                                                    \
            failures++;                                                                   \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                 \
    } while (0)

static bool near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}
static bool near(Vec3 a, Vec3 b, float eps = 1e-4f) {
    return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps);
}

static void testMath() {
    Mat4 m = translate({1, 2, 3}) * rotate(radians(90), {0, 0, 1}) * scale({2, 2, 2});
    CHECK(near(transformPoint(m, {1, 0, 0}), {1, 4, 3}));
    Mat4 i = inverse(m);
    CHECK(near(transformPoint(i, transformPoint(m, {0.3f, -2, 5})), {0.3f, -2, 5}));
    CHECK(near(maxScale(m), 2));
    Mat4 n = normalMatrix(scale({2, 1, 1}));
    CHECK(near(normalize(transformVector(n, {1, 1, 0})), normalize(Vec3{0.5f, 1, 0})));
    Mat4 v = lookAt({0, -10, 0}, {0, 0, 0}, {0, 0, 1});
    CHECK(near(transformPoint(v, {0, 0, 0}), {0, 0, -10}));
}

static void testBounds() {
    Sphere a{{0, 0, 0}, 1};
    Sphere b{{4, 0, 0}, 1};
    a.extend(b);
    CHECK(near(a.center, {2, 0, 0}) && near(a.radius, 3));
    Sphere c{{0, 0, 0}, 5};
    c.extend({{1, 0, 0}, 1});
    CHECK(near(c.radius, 5));

    Mat4 vp = perspective(radians(90), 1, 1, 100) * lookAt({0, 0, 0}, {0, 1, 0}, {0, 0, 1});
    Frustum f = Frustum::fromMatrix(vp);
    CHECK(f.test({{0, 10, 0}, 1}) == Frustum::Inside);
    CHECK(f.test({{0, -10, 0}, 1}) == Frustum::Outside);
    CHECK(f.test({{0, 200, 0}, 1}) == Frustum::Outside);
    CHECK(f.test({{0, 100, 0}, 2}) == Frustum::Intersects);
    CHECK(f.test({{30, 10, 0}, 1}) == Frustum::Outside);
}

static void testScene() {
    auto root = scene::make<scene::Group>();
    auto a = scene::make<scene::Group>();
    auto b = scene::make<scene::Group>();
    root->addChild(a);
    a->addChild(b);
    CHECK(root->bounds().empty());
    scene::LOD lod;
    lod.setRanges({0, 10, 100});
    lod.addChild(scene::make<scene::Group>());
    lod.addChild(scene::make<scene::Group>());
    CHECK(lod.select(5) == 0 && lod.select(50) == 1 && lod.select(500) == -1);
    scene::Switch sw;
    sw.setValue(1);
    CHECK(!sw.isActive(0) && sw.isActive(1));
    sw.setValue(scene::Switch::kAll);
    CHECK(sw.isActive(0));
    auto area = scene::make<scene::Trigger>();
    area->setCylinder(10, 5);
    area->setMatrix(translate({100, 0, 0}));
    root->addChild(area);
    std::vector<uint32_t> entered;
    std::vector<uint32_t> left;
    area->onEnter = [&](uint32_t id) {
        entered.push_back(id);
    };
    area->onLeave = [&](uint32_t id) {
        left.push_back(id);
    };
    scene::checkTriggers(*root, {{1, {105, 0, 2}}, {2, {100, 0, 6}}});
    CHECK(entered.size() == 1 && entered[0] == 1 && left.empty());
    scene::checkTriggers(*root, {{1, {120, 0, 2}}, {2, {100, 0, 4}}});
    CHECK(entered.size() == 2 && entered[1] == 2 && left.size() == 1 && left[0] == 1);
    scene::checkTriggers(*root, {});
    CHECK(left.size() == 2 && area->inside().empty());
    scene::Trigger sphere;
    sphere.setSphere(2);
    CHECK(sphere.contains({1, 1, 1}) && !sphere.contains({2, 2, 0}));
    scene::Trigger box;
    box.setBox({{-1, -2, 0}, {3, 4, 5}});
    CHECK(box.contains({2, -1, 4}) && !box.contains({2, -3, 4}));
    root->removeChild(area.get());
    scene::Instancer trees;
    std::vector<scene::Placement> placed;
    for (int i = 0; i < 6; i++) {
        scene::Placement p;
        p.position = {(float)(i % 2) * 1000 + 10, (float)(i / 2) * 1000 + 20, 5};
        p.scale = 1 + (float)i;
        placed.push_back(p);
    }
    trees.setPlacements(placed);
    const auto &cells = trees.cells();
    CHECK(cells.size() == 6 && trees.placements().size() == 6);
    uint32_t inCells = 0;
    for (const auto &c : cells) {
        inCells += c.end - c.begin;
        CHECK(c.end - c.begin == 1 && near(c.maxScale, trees.placements()[c.begin].scale));
    }
    CHECK(inCells == 6);
    std::vector<std::string> order;
    a->setAppCallbacks(
        [&](scene::Node &n) {
            order.push_back("before " + n.name());
        },
        [&](scene::Node &n) {
            order.push_back("after " + n.name());
        });
    a->setName("a");
    b->setAppCallbacks([&](scene::Node &n) {
        order.push_back("b");
        n.setMatrix(translate({1, 0, 0}));
    });
    scene::app(*root);
    CHECK(order.size() == 3 && order[0] == "before a" && order[1] == "b" && order[2] == "after a");
    CHECK(near(b->matrix()[3].x, 1));
    b->setAppMask(2);
    order.clear();
    scene::app(*root, 1);
    CHECK(order.size() == 2);
    CHECK(root->findChild("x") == nullptr);
    b->setName("x");
    CHECK(root->findChild("x") == b);
}

static void testLoaders(const std::string &dir) {
    std::string err;
    auto model = assets::loadModel(dir + "/quad.obj", &err);
    CHECK(model != nullptr);
    if (!model) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return;
    }
    CHECK(model->meshes.size() == 2);
    CHECK(model->materials.size() == 1);
    const assets::Material &red = model->materials[0];
    CHECK(near(red.diffuse.x, 1) && near(red.diffuse.y, 0) && near(red.diffuse.w, 0.5f));
    CHECK(red.alpha == assets::AlphaMode::BLEND);
    CHECK(near(red.shininess, 32));
    const assets::Mesh &cube = model->meshes[0];
    CHECK(cube.indices.size() == 36 && cube.vertices.size() == 24);
    bool flat = true;
    for (size_t i = 0; i < cube.indices.size(); i += 3) {
        const assets::Vertex &a = cube.vertices[cube.indices[i]];
        const assets::Vertex &b = cube.vertices[cube.indices[i + 1]];
        const assets::Vertex &c = cube.vertices[cube.indices[i + 2]];
        Vec3 face = normalize(cross(b.position - a.position, c.position - a.position));
        for (const assets::Vertex *v : {&a, &b, &c}) {
            flat = flat && near(v->normal, face);
        }
        flat = flat && dot(face, a.position + b.position + c.position) > 0;
    }
    CHECK(flat);
    {
        assets::Mesh cone;
        cone.vertices.push_back({});
        cone.vertices[0].position = {0, 0, 0};
        for (int i = 0; i < 8; i++) {
            assets::Vertex v;
            float a = radians(45.0f * i);
            v.position = {std::cos(a), std::sin(a), -std::tan(radians(20.0f))};
            cone.vertices.push_back(v);
        }
        for (uint32_t i = 0; i < 8; i++) {
            cone.indices.insert(cone.indices.end(), {0, 1 + i, 1 + (i + 1) % 8});
        }
        cone.computeNormals();
        int poles = 0;
        for (const assets::Vertex &v : cone.vertices) {
            if (near(v.position, {0, 0, 0})) {
                poles++;
                CHECK(near(v.normal, {0, 0, 1}));
            }
        }
        CHECK(poles == 1);
    }
    CHECK(near(cube.bounds.min, {-1, -1, -1}) && near(cube.bounds.max, {1, 1, 1}));
    const assets::Mesh &quad = model->meshes[1];
    CHECK(quad.material == 0 && quad.indices.size() == 6);
    CHECK(near(quad.vertices[2].uv.x, 1) && near(quad.vertices[2].uv.y, 1));
    CHECK(near(model->bounds().max, {1, 1, 1}));

    assets::Image img;
    CHECK(assets::loadImage(dir + "/rgb2x2.rgb", img, &err));
    CHECK(img.width == 2 && img.height == 2 && img.channels == 3);
    if (img.valid()) {
        CHECK(img.pixels[0] == 255 && img.pixels[1] == 0 && img.pixels[2] == 0);
        CHECK(img.pixels[3] == 0 && img.pixels[4] == 255 && img.pixels[5] == 0);
        CHECK(img.pixels[6] == 0 && img.pixels[7] == 0 && img.pixels[8] == 255);
        CHECK(img.pixels[9] == 255 && img.pixels[10] == 0 && img.pixels[11] == 255);
    }
    CHECK(!assets::loadModel(dir + "/missing.obj", &err));
}

// a binary Softimage model of the version 2.1, 2.65 or 3.0: a null model with a material, then its two children, 10 up: a square
// of 2 with two materials, and a triangle without a material, which takes the one of its parent
static std::string hrcFile(float version) {
    const bool old = version < 2.5f;
    const bool recent = version > 2.9f;
    std::string d("S\x80\xf6\x34", 4);
    auto u16 = [&d](unsigned int v) {
        d.push_back((char)(v >> 8));
        d.push_back((char)v);
    };
    // a count or an index
    auto number = [&](unsigned int v) {
        if (!old) {
            u16(0);
        }
        u16(v);
    };
    auto list = [&](std::initializer_list<float> values) {
        for (float f : values) {
            uint32_t bits;
            std::memcpy(&bits, &f, 4);
            u16(bits >> 16);
            u16(bits & 0xffff);
        }
    };
    auto fields = [&](unsigned int structure, std::initializer_list<unsigned int> ids) {
        u16(structure);
        u16((unsigned int)ids.size() + 1);
        for (unsigned int id : ids) {
            u16(id);
        }
        u16(0);
    };
    auto start = [&](const char *name, unsigned int type) {
        d += name;
        d.push_back('\0');
        u16(type);
    };
    auto polygon = [&](std::initializer_list<unsigned int> corners, unsigned int material) {
        u16((unsigned int)corners.size());
        for (unsigned int c : corners) {
            number(c);
            if (recent) {
                list({0, 0, 1, 0.5f, 0.5f});
            }
        }
        u16(material);
        if (recent) {
            u16(0);
        }
    };
    auto points = [&](std::initializer_list<Vec2> values) {
        u16(0);
        list({60});
        number((unsigned int)values.size());
        for (Vec2 p : values) {
            list({p.x, p.y, 0});
            u16(0);
        }
    };
    auto end = [&](float up, std::initializer_list<float> diffuses) {
        if (!old) {
            u16(0xffff);
        }
        list({1, 1, 1, 0, 0, 0, 0, up, 0});
        u16((unsigned int)diffuses.size());
        u16(0);
        for (float diffuse : diffuses) {
            d += std::string("\x10\x33\0\0\4", 5);
            d.append(old ? 0 : 6, '\0');
            list({0.5f, 0.5f, 0.5f, diffuse, 0, 0, 0, 0, 0, 2, 0, 0, 1});
            d.append(recent ? 55 : 8, '\0');
        }
        d.append(recent ? 26 : old ? 0 : 18, '\0');
    };
    list({version});
    d.append(80, '\0');
    d += "PROT";
    if (old) {
        fields(5, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
        fields(8, {6, 2, 3, 4, 5});
        fields(10, {2, 3});
        fields(11, {1});
        fields(13, {1, 2, 3, 4, 5, 6, 7, 13, 11, 16, 17});
    } else if (recent) {
        fields(5, {1, 2, 3, 12, 4, 5, 6, 7, 8, 9, 14, 23, 10, 11});
        fields(8, {6, 2, 7, 8, 9});
        fields(10, {2, 3, 4});
        fields(11, {3, 2, 4});
        fields(13, {1, 2, 14, 15, 3, 4, 5, 6, 7, 13, 11, 16, 17, 18});
    } else {
        fields(5, {1, 2, 3, 12, 4, 5, 6, 7, 8, 9, 14, 10, 11});
        fields(8, {6, 2, 7, 8, 9});
        fields(10, {2, 3});
        fields(11, {3});
        fields(13, {1, 2, 14, 15, 3, 4, 5, 6, 7, 13, 11, 16, 17});
    }
    u16(0);
    d += "HRCH";
    start("root", 0);
    end(10, {0.5f});
    u16(1);
    start("square", 4);
    points({Vec2(0, 0), Vec2(2, 0), Vec2(2, 2), Vec2(0, 2)});
    number(2);
    polygon({0, 1, 2}, 0);
    polygon({0, 2, 3}, 1);
    number(0);
    end(0, {0.25f, 0.75f});
    u16(0);
    u16(1);
    start("triangle", 4);
    points({Vec2(0, 0), Vec2(1, 0), Vec2(1, 1)});
    number(1);
    polygon({0, 1, 2}, 0xffff);
    number(0);
    end(0, {});
    u16(0);
    u16(0);
    u16(0);
    return d;
}

static void testHrc() {
    const std::string path = "r4_test.hrc";
    std::string err;
    for (float version : {2.1f, 2.65f, 3.0f}) {
        const std::string d = hrcFile(version);
        std::ofstream(path, std::ios::binary) << d;
        auto m = assets::loadModel(path, &err);
        CHECK(m != nullptr);
        if (!m) {
            std::printf("  %s\n", err.c_str());
            continue;
        }
        CHECK(m->nodes.size() == 4 && m->nodes[1].children.size() == 2 && m->nodes[2].name == "square");
        CHECK(m->meshes.size() == 3 && m->materials.size() == 3);
        CHECK(near(m->materials[m->meshes[1].material].diffuse.x, 0.75f) && near(m->materials[m->meshes[2].material].diffuse.x, 0.5f));
        // Y up turned to Z up
        const Box b = m->bounds();
        CHECK(near(b.min, {0, 0, 10}) && near(b.max, {2, 0, 12}));
        // cut at any place: refused, no crash
        bool refused = true;
        for (size_t n = 0; n < d.size(); n += 7) {
            std::ofstream(path, std::ios::binary) << d.substr(0, n);
            refused = refused && !assets::loadModel(path, &err);
        }
        CHECK(refused);
    }
    std::remove(path.c_str());
}

// the loaders of the old formats, on the small files of tests/data
static void testLegacyFormats(const std::string &dir) {
    std::string err;
    auto ext = assets::modelExtensions();
    // the 12 formats of R4nkine first, then those of Assimp when it is there
    CHECK(ext.size() >= 14 && ext[0] == "obj" && ext[9] == "cflt" && ext[10] == "sv" && ext[11] == "iv" && ext[13] == "glb");
    testHrc();

    auto d = assets::loadModel(dir + "/plane.d", &err);
    CHECK(d != nullptr);
    if (d) {
        CHECK(d->nodes.size() == 4 && d->meshes.size() == 2);
        CHECK(d->nodes[2].mask == 0x1 && d->nodes[3].mask == 0x8);
        CHECK(near(translationOf(d->nodes[2].local), {0, 1, 0}));
        CHECK(d->defaultState == 0xff03);
        const assets::Material &lit = d->materials[d->meshes[0].material];
        CHECK(lit.shading == assets::Shading::PHONG && near(lit.diffuse.x, 0.7f) && !lit.doubleSided);
        const assets::Mesh &shadow = d->meshes[1];
        CHECK(d->materials[shadow.material].shading == assets::Shading::UNLIT);
        CHECK((shadow.vertices[0].color & 0xffffff) == 0x0000ff);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }

    auto y = assets::loadModel(dir + "/cube.ydl", &err);
    CHECK(y != nullptr);
    if (y) {
        size_t tris = 0;
        float zmax = -1;
        bool red = false;
        for (const auto &m : y->meshes) {
            tris += m.indices.size() / 3;
            for (const auto &v : m.vertices) {
                zmax = std::max(zmax, v.position.z);
                red = red || (v.color & 0xffffff) == 0x0000ff;
            }
        }
        CHECK(tris == 4 && near(zmax, 2) && red);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }

    auto b = assets::loadModel(dir + "/square.bin", &err);
    CHECK(b && b->meshes.size() == 1 && b->meshes[0].indices.size() == 6);
    if (b) {
        CHECK(near(b->meshes[0].vertices[2].position, {1, 1, 0}) && near(b->meshes[0].vertices[0].normal, {0, 0, 1}));
    }

    auto p = assets::loadModel(dir + "/quad.pfb", &err);
    CHECK(p != nullptr);
    if (p) {
        CHECK(p->meshes.size() == 1 && p->meshes[0].indices.size() == 6);
        CHECK(near(p->meshes[0].bounds.max, {2, 1, 0}));
        CHECK((p->meshes[0].vertices[0].color & 0xffffff) == 0x0000ff);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }

    auto w = assets::loadModel(dir + "/quad.dwb", &err);
    CHECK(w != nullptr);
    if (w) {
        CHECK(w->meshes.size() == 1 && w->meshes[0].indices.size() == 6);
        CHECK(near(w->meshes[0].bounds.max, {3, 1, 0}) && w->meshes[0].vertices[0].color == 0xff00ff00u);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }

    // a color table of 512 packed colors (the files of Macau): the face red
    auto f512 = assets::loadModel(dir + "/tri512.flt", &err);
    CHECK(f512 && f512->meshes.size() == 1 && (f512->meshes[0].vertices[0].color & 0xffffff) == 0x0000ff);

    // the zones of the SGI demos: the cubes are volumes, not meshes; the triangle is drawn
    auto zf = assets::loadModel(dir + "/zones.flt", &err);
    CHECK(zf && zf->meshes.size() == 1 && zf->zones.size() == 2);
    if (zf && zf->zones.size() == 2) {
        for (const assets::Zone &z : zf->zones) {
            const std::string &group = zf->nodes[z.node].name;
            CHECK((group == "z1" && z.switchOn && z.planes.size() == 6) || (group == "z2" && !z.switchOn && z.planes.size() == 6));
            CHECK(z.contains({0.5f, 1, 1.5f}) && z.contains({0.99f, 1.99f, 2.99f}) && !z.contains({1.5f, 1, 1.5f}) && !z.contains({0.5f, 1, -0.5f}));
        }
        for (const assets::Node &n : zf->nodes) {
            CHECK(!(n.name == "box1" || n.name == "box2") || (n.meshes.empty() && n.isectMask == 0));
        }
    }

    auto f = assets::loadModel(dir + "/tri.flt", &err);
    CHECK(f != nullptr);
    if (f) {
        CHECK(f->meshes.size() == 1 && f->meshes[0].indices.size() == 3);
        CHECK((f->meshes[0].vertices[0].color & 0xffffff) == 0xff0000);
        CHECK(f->materials[f->meshes[0].material].shading == assets::Shading::UNLIT);
        bool named = false;
        for (const auto &n : f->nodes) {
            named = named || n.name == "g1";
        }
        CHECK(named);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }

    auto g = assets::loadModel(dir + "/lines.gset", &err);
    CHECK(g && g->meshes.size() == 1 && g->meshes[0].primitive == assets::Primitive::LINES && g->meshes[0].indices.size() == 4);
}

// billboards, instancers, PNG, glTF
static void testStep2(const std::string &dir) {
    scene::Billboard bb;
    Vec3 face = transformVector(bb.rotationFor({5, 0, 0}), {0, -1, 0});
    CHECK(near(face, {1, 0, 0}));
    face = transformVector(bb.rotationFor({0, 3, 4}), {0, -1, 0});
    CHECK(near(face, {0, 1, 0}));
    bb.setMode(scene::Billboard::Mode::Point);
    face = transformVector(bb.rotationFor({0, 3, 4}), {0, -1, 0});
    CHECK(near(face, normalize(Vec3{0, 3, 4})));

    auto mesh = std::make_shared<render::GpuMesh>();
    mesh->bounds = {{0, 0, 0}, 1};
    scene::Instancer inst;
    inst.addLevel({{{mesh, nullptr}, Mat4()}}, 50);
    inst.addLevel({{{mesh, nullptr}, scale({0.5f, 0.5f, 0.5f})}}, 200);
    inst.addInstance(translate({10, 0, 0}));
    inst.addInstance(translate({-10, 0, 0}));
    const Sphere &s = inst.bounds();
    CHECK(near(s.center, {0, 0, 0}) && s.radius >= 11 && s.radius < 12);
    CHECK(inst.select(10) == 0 && inst.select(100) == 1 && inst.select(500) == -1);

    auto root = scene::make<scene::Group>();
    auto body = scene::make<scene::Geode>();
    auto shadow = scene::make<scene::Geode>();
    body->addDrawable({mesh, nullptr});
    shadow->addDrawable({mesh, nullptr});
    body->setMask(0x1);
    shadow->setMask(0x8);
    body->setMatrix(translate({0, 0, 2}));
    root->addChild(body);
    root->addChild(shadow);
    CHECK(scene::collectParts(*root).size() == 2);
    auto parts = scene::collectParts(*root, 0x1);
    CHECK(parts.size() == 1 && near(translationOf(parts[0].local), {0, 0, 2}));

    std::string err;
    assets::Image img;
    CHECK(assets::loadImage(dir + "/rgba2x2.png", img, &err));
    if (img.valid()) {
        CHECK(img.width == 2 && img.height == 2 && img.channels == 4);
        CHECK(img.pixels[0] == 0 && img.pixels[2] == 255);
        CHECK(img.pixels[4] == 255 && img.pixels[7] == 128);
        CHECK(img.pixels[8] == 255 && img.pixels[9] == 0 && img.pixels[13] == 255);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }

    auto g = assets::loadModel(dir + "/tri.gltf", &err);
    CHECK(g != nullptr);
    if (g) {
        CHECK(g->meshes.size() == 1 && g->meshes[0].indices.size() == 3);
        CHECK(g->nodes.size() == 2 && g->nodes[0].children.size() == 1);
        CHECK(g->nodes[1].name == "tri" && near(translationOf(g->nodes[1].local), {0, 0, 5}));
        const assets::Material &m = g->materials[g->meshes[0].material];
        CHECK(m.name == "half" && near(m.diffuse.x, 0.5f) && m.doubleSided && m.diffuseImage == 0);
        CHECK(near(m.metallic, 0) && near(m.roughness, 1));
        CHECK(g->images.size() == 1 && g->images[0].width == 2);
        CHECK(near(g->meshes[0].vertices[2].uv.y, 0) && near(g->meshes[0].vertices[0].uv.y, 1));
        Box b = g->bounds();
        CHECK(near(b.min.y, -5) && near(b.max.z, 1));
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }
    // glass: a blend that lets 85 % of the light through; the emissive strength multiplies the emissive color
    auto glass = assets::loadModel(dir + "/glass.gltf", &err);
    CHECK(glass != nullptr);
    if (glass) {
        const assets::Material &m = glass->materials[glass->meshes[0].material];
        CHECK(m.alpha == assets::AlphaMode::BLEND && near(m.diffuse.w, 0.15f));
        CHECK(near(m.emissive.x, 0.2f) && near(m.emissive.z, 0.6f));
        CHECK(near(m.metallic, 0) && near(m.roughness, 0) && m.emissiveImage < 0);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }
    // OBJ without a .mtl: the groups lod0 and lod1 under a LOD node, the named materials
    auto lods = assets::loadModel(dir + "/lods.obj", &err);
    CHECK(lods != nullptr);
    if (lods) {
        CHECK(lods->nodes.size() == 4 && lods->nodes[0].children.size() == 1);
        const assets::Node &lodNode = lods->nodes[lods->nodes[0].children[0]];
        CHECK(lodNode.kind == assets::NodeKind::LOD && lodNode.children.size() == 2 && lodNode.lodRanges.size() == 3);
        CHECK(near(lodNode.lodRanges[0], 0) && lodNode.lodRanges[1] > 0 && lodNode.lodRanges[2] > 1e20f);
        CHECK(lods->nodes[lodNode.children[0]].meshes.size() == 2 && lods->nodes[lodNode.children[1]].meshes.size() == 1);
        const assets::Material &orange = lods->materials[0];
        const assets::Material &glass = lods->materials[1];
        const assets::Material &body = lods->materials[2];
        CHECK(orange.name == "rgb_FF8000" && near(orange.diffuse.x, 1) && near(orange.diffuse.y, 128.0f / 255) && near(orange.diffuse.z, 0));
        CHECK(glass.alpha == assets::AlphaMode::BLEND && glass.diffuse.w < 1 && glass.doubleSided);
        CHECK(near(body.diffuse.x, 0.6f) && body.alpha == assets::AlphaMode::NONE);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }
    // a normal map and its scale; the quad beside it has none
    auto bump = assets::loadModel(dir + "/bump.gltf", &err);
    CHECK(bump != nullptr);
    if (bump) {
        const assets::Material &mapped = bump->materials[bump->meshes[0].material];
        const assets::Material &real = bump->materials[bump->meshes[1].material];
        CHECK(mapped.normalImage == 0 && near(mapped.normalScale, 0.5f) && real.normalImage < 0);
        CHECK(bump->images.size() == 1 && bump->images[0].width == 128 && bump->images[0].channels == 3);
    } else {
        std::fprintf(stderr, "%s\n", err.c_str());
    }
}

static void testRaster() {
    using namespace r4::raster;
    Surface s(32, 20);
    s.clear(5);
    CHECK(s.get(0, 0) == 5 && s.get(31, 19) == 5);
    s.pixel(3, 4, 9);
    s.pixel(40, 4, 9);
    CHECK(s.get(3, 4) == 9);
    s.line(0, 0, 9, 9, 7);
    CHECK(s.get(5, 5) == 7 && s.get(9, 9) == 7);
    s.fillRect(10, 2, 4, 3, 1);
    CHECK(s.get(10, 2) == 1 && s.get(13, 4) == 1 && s.get(14, 4) == 5);
    s.rect(20, 2, 5, 5, 2);
    CHECK(s.get(20, 2) == 2 && s.get(24, 6) == 2 && s.get(22, 4) == 5);
    s.fillCircle(16, 10, 3, 3);
    CHECK(s.get(16, 10) == 3 && s.get(19, 10) == 3 && s.get(16, 14) == 5);
    s.setClip(0, 0, 8, 8);
    s.fillRect(0, 0, 32, 20, 4);
    CHECK(s.get(7, 7) == 4 && s.get(8, 8) != 4);
    s.resetClip();
    s.fillTriangle(0, 19, 6, 19, 0, 13, 6);
    CHECK(s.get(1, 18) == 6);
    Surface sprite(2, 2);
    sprite.clear(255);
    sprite.pixel(0, 0, 10);
    Surface t(4, 4);
    t.clear(0);
    t.blit(sprite, 1, 1, 0, 0, 0, 0, 3);
    CHECK(t.get(1, 1) == 13 && t.get(2, 2) == 0);
    t.scroll(1, 0, 8);
    CHECK(t.get(2, 1) == 13 && t.get(0, 1) == 8);
    Surface txt(60, 20);
    txt.clear(0);
    int w = txt.text(Font::builtin(13), 0, 0, "R4", 15);
    int lit = 0;
    for (int y = 0; y < 20; y++) {
        for (int x = 0; x < 60; x++) {
            lit += txt.get(x, y) == 15;
        }
    }
    CHECK(w > 10 && lit > 20 && Font::builtin(40).height > Font::builtin(13).height);
    Surface c(8, 8, Format::RGBA8);
    c.clear(rgba(0, 0, 255));
    c.blend = true;
    c.fillRect(0, 0, 4, 4, rgba(255, 0, 0, 128));
    uint32_t p = c.get(1, 1);
    CHECK(red(p) > 100 && blue(p) > 100 && alpha(p) == 255);
    Palette vga = Palette::vga();
    CHECK(vga.colors[15] == rgba(255, 255, 255) && vga.nearest(250, 250, 250) == 15);
    CHECK(vga.fadedTo(rgba(0, 0, 0), 1).colors[15] == rgba(0, 0, 0));
    CHECK(vga.rotated(1, 3, 1).colors[2] == vga.colors[1]);
    Surface i(2, 1);
    i.pixel(0, 0, 15);
    i.pixel(1, 0, 255);
    uint8_t out[8];
    i.toRGBA(&vga, out);
    CHECK(out[0] == 255 && out[3] == 255 && out[7] == 0);
}

// the axes of R4nkine and their conversions (r4/axes.h)
static void testAxes() {
    using namespace r4::axes;
    CHECK(near(fromYUp({0, 1, 0}), kUp));
    CHECK(near(fromYUp({0, 0, -1}), kForward));
    CHECK(near(fromYUp({1, 0, 0}), kRight));
    Vec3 p{1.5f, -2.0f, 3.25f};
    CHECK(near(toYUp(fromYUp(p)), p));
    CHECK(near(transformPoint(fromYUpMatrix(), p), fromYUp(p)));
    CHECK(near(transformPoint(toYUpMatrix(), fromYUp(p)), p));
    CHECK(near(dot(cross(kRight, kForward), kUp), 1));
    Mat4 yUpTurn = rotate(radians(30.0f), {0, 1, 0});
    CHECK(near(transformPoint(transformFromYUp(yUpTurn), kForward), transformPoint(rotate(radians(30.0f), kUp), kForward)));
    CHECK(near(headingOf(kForward), 0) && near(headingOf(-kRight), 90) && near(headingOf(kRight), -90));
    CHECK(near(pitchOf(kUp), 90) && near(pitchOf(kForward), 0) && near(heightOf({4, 5, 6}), 6));
    render::Orbit orbit;
    orbit.setAngles(-140, 20, 10);
    float h;
    float pi;
    float r;
    orbit.angles(h, pi, r);
    CHECK(near(h, -140, 1e-3f) && near(pi, 20, 1e-3f) && near(r, 10, 1e-3f));
}

// the scalers keep the sizes, flat images, hard edges and clear texels, and smooth oblique lines
static void testUpscale() {
    using namespace r4::assets;
    auto make = [](int w, int h, auto color) {
        Image img;
        img.width = w;
        img.height = h;
        img.channels = 4;
        img.pixels.resize((size_t)w * h * 4);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                uint32_t c = color(x, y);
                std::memcpy(&img.pixels[((size_t)y * w + x) * 4], &c, 4);
            }
        }
        return img;
    };
    auto at = [](const Image &img, int x, int y) {
        uint32_t c;
        std::memcpy(&c, &img.pixels[((size_t)y * img.width + x) * 4], 4);
        return c;
    };
    Image flat = make(8, 6, [](int, int) {
        return 0xff3366ccu;
    });
    for (Upscale u : {Upscale::SAI_2X, Upscale::XBR_2X, Upscale::XBR_4X}) {
        Image big = upscale(flat, u);
        int k = upscaleFactor(u);
        CHECK(big.width == 8 * k && big.height == 6 * k && big.channels == 4);
        bool same = true;
        for (int y = 0; y < big.height; y++) {
            for (int x = 0; x < big.width; x++) {
                same = same && at(big, x, y) == 0xff3366ccu;
            }
        }
        CHECK(same);
    }
    Image edge = make(8, 8, [](int x, int) {
        return x < 4 ? 0xffffffffu : 0x00000000u;
    });
    edge.clampS = edge.clampT = true;
    Image sharp = upscale(edge, Upscale::XBR_2X);
    CHECK(at(sharp, 7, 5) == 0xffffffffu && at(sharp, 8, 5) == 0x00000000u);
    Image stairs = make(8, 8, [](int x, int y) {
        return x > y ? 0xff000000u : 0xffffffffu;
    });
    stairs.clampS = stairs.clampT = true;
    Image big = upscale(stairs, Upscale::XBR_2X);
    int between = 0;
    for (int y = 0; y < big.height; y++) {
        for (int x = 0; x < big.width; x++) {
            uint32_t c = at(big, x, y);
            between += c != 0xff000000u && c != 0xffffffffu;
        }
    }
    CHECK(between > 0);
    CHECK(std::string(upscaleName(Upscale::XBR_4X)) == "xBR 4x");
}

// the compact instances: their matrix about the up axis, their bounds
static void testPlacements() {
    using namespace r4::scene;
    Instancer inst;
    Placement p;
    p.position = {10, 20, 30};
    p.heading = r4::radians(90.0f);
    p.scale = 2;
    p.scaleUp = 3;
    Mat4 m = inst.matrixOf(p);
    CHECK(near(transformPoint(m, {1, 0, 0}), {10, 22, 30}));
    CHECK(near(transformPoint(m, {0, 0, 1}), {10, 20, 33}));
    inst.setUp({0, 1, 0});
    m = inst.matrixOf(p);
    CHECK(near(transformPoint(m, {0, 1, 0}), {10, 23, 30}));
    CHECK(near(transformPoint(m, {1, 0, 0}), {10, 20, 28}));
    CHECK(inst.count() == 0);
    inst.setPlacements({p, p});
    CHECK(inst.count() == 2);
}

static std::string chunk3ds(unsigned int id, const std::string &data) {
    const uint32_t size = (uint32_t)data.size() + 6;
    std::string c;
    for (uint32_t v : {id & 0xff, id >> 8, size & 0xff, size >> 8 & 0xff, size >> 16 & 0xff, size >> 24}) {
        c.push_back((char)v);
    }
    return c + data;
}

// a triangle in a 3DS file: as it is, with zeros at the end, and after a transfer in text mode (CR LF for each LF and each CR)
static void testRepair3ds() {
    std::string points("\3\0", 2);
    for (float f : {0.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 10.0f, 0.0f}) {
        points.append(reinterpret_cast<const char *>(&f), 4);
    }
    const std::string faces("\1\0\0\0\1\0\2\0\0\0", 10);
    const std::string mesh = chunk3ds(0x4100, chunk3ds(0x4110, points) + chunk3ds(0x4120, faces));
    const std::string object = chunk3ds(0x4000, std::string("tri\0", 4) + mesh);
    // 13, a CR: the size of the chunk of the name
    const std::string material = chunk3ds(0xAFFF, chunk3ds(0xA000, std::string("yellow\0", 7)));
    // the size of the version chunk, 10, is a LF
    const std::string good = chunk3ds(0x4D4D, chunk3ds(0x0002, std::string("\3\0\0\0", 4)) + chunk3ds(0x3D3D, material + object));
    const std::string padded = good + std::string(7, '\0');
    auto textMode = [](const std::string &data) {
        std::string out;
        for (char c : data) {
            if (c == '\n' || c == '\r') {
                out += "\r\n";
            } else {
                out.push_back(c);
            }
        }
        return out;
    };
    std::string cut = textMode(good);
    cut.resize(cut.size() - 4);
    const std::string path = "r4_test_repair.3ds";
    auto load = [&path](const std::string &data) {
        std::ofstream(path, std::ios::binary) << data;
        std::string err;
        auto m = assets::loadModel(path, &err);
        return m && m->meshes.size() == 1 && m->meshes[0].indices.size() == 3 && near(m->bounds().max.x, 10.0f);
    };
    CHECK(load(good));
    CHECK(load(padded));
    CHECK(load(textMode(good)));
    CHECK(load(textMode(padded)));
    CHECK(!load(cut));
    std::remove(path.c_str());
}

// the other formats, when R4nkine is built with Assimp
static void testAssimp(const std::string &dir) {
    std::vector<std::string> ext = assets::assimpExtensions();
    if (ext.empty()) {
        std::string err;
        CHECK(!assets::loadModel(dir + "/quad.ply", &err) && !err.empty());
        return;
    }
    CHECK(std::find(ext.begin(), ext.end(), "fbx") != ext.end());
    testRepair3ds();
    // the same texture coordinates as the loaders of R4nkine, for a format with v from the bottom (OBJ) and one with v from
    // the top (glTF)
    for (const char *file : {"/quad.obj", "/tri.gltf"}) {
        std::string why;
        auto own = assets::loadModel(dir + file, &why);
        auto other = assets::loadAssimp(dir + file, &why);
        CHECK(own && other);
        if (own && other) {
            bool same = true;
            for (const assets::Vertex &a : own->meshes[0].vertices) {
                bool found = false;
                for (const assets::Vertex &b : other->meshes[0].vertices) {
                    found = found || (length(a.position - b.position) < 1e-4f && near(a.uv.x, b.uv.x) && near(a.uv.y, b.uv.y));
                }
                same = same && found;
            }
            CHECK(same);
        }
    }
    std::vector<std::string> all = assets::modelExtensions();
    CHECK(std::count(all.begin(), all.end(), "obj") == 1);
    std::string err;
    auto m = assets::loadModel(dir + "/quad.ply", &err);
    CHECK(m != nullptr);
    if (!m) {
        std::printf("  %s\n", err.c_str());
        return;
    }
    CHECK(m->meshes.size() == 1 && m->meshes[0].vertices.size() == 4 && m->meshes[0].indices.size() == 6);
    CHECK(m->meshes[0].material >= 0 && m->materials[m->meshes[0].material].vertexColors);
    CHECK(m->meshes[0].vertices[0].color == 0xff0000ffu);
    // Y up turned to Z up at the root: the quad in the XY plane of the file stands in the XZ plane
    Box b = m->bounds();
    CHECK(near(b.min, {0, 0, 0}) && near(b.max, {1, 0, 1}));
}

// a cube of side 1 about the origin, its faces counterclockwise from outside, with its triangles for ISECT and no GPU buffers
static std::shared_ptr<render::GpuMesh> isectCube() {
    assets::Mesh m;
    for (int i = 0; i < 8; i++) {
        assets::Vertex v;
        v.position = {i & 1 ? 0.5f : -0.5f, i & 2 ? 0.5f : -0.5f, i & 4 ? 0.5f : -0.5f};
        m.vertices.push_back(v);
    }
    const uint32_t quads[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto &q : quads) {
        m.indices.insert(m.indices.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
    }
    auto g = std::make_shared<render::GpuMesh>();
    g->box = {{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};
    g->bounds = sphereOf(g->box);
    g->triangles = scene::TriangleSet::fromMesh(m);
    return g;
}

static scene::NodePtr isectGeode(const std::shared_ptr<render::GpuMesh> &mesh, const Mat4 &m, const char *name) {
    auto g = scene::make<scene::Geode>();
    g->setName(name);
    g->addDrawable({mesh, nullptr});
    g->setMatrix(m);
    return g;
}

// the sky: by the name of its texture or material, unlit and without shadows; not a skyscraper
static void testMarkSky() {
    assets::Model m;
    for (const char *n : {"texture/clouds.pfi", "skyscraper.rgb", "sky.int"}) {
        assets::Image img;
        img.name = n;
        m.images.push_back(img);
        assets::Material mat;
        mat.diffuseImage = (int)m.images.size() - 1;
        m.materials.push_back(mat);
    }
    assets::Material dome;
    dome.name = "SkyDome";
    m.materials.push_back(dome);
    CHECK(assets::markSky(m) == 3);
    CHECK(m.materials[0].shading == assets::Shading::UNLIT && !m.materials[0].castShadows && !m.materials[0].receiveShadows);
    CHECK(m.materials[1].shading == assets::Shading::PHONG && m.materials[1].castShadows);
    CHECK(m.materials[2].shading == assets::Shading::UNLIT && m.materials[3].shading == assets::Shading::UNLIT);
}

// a SuperViewer file: a material, a model with an L (concave) cut into 4 triangles of the same area as the L
static void testSuperViewer() {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "r4_tests_l.sv";
    {
        std::ofstream out(file);
        out << "/* SuperViewer Model File\nmaterial 1  0.2 0.2 0.2  0.8 0.1 0.1  0 0 0  10  0 0 0\nmodel L\nmaterial 1\nbackface on\nconcave\n"
               "poly3d 7\n0 0 0\n2 0 0\n2 1 0\n1 1 0\n1 2 0\n0 2 0\n0 0 0\nendmodel\n";
    }
    std::string err;
    auto m = assets::loadModel(file.string(), &err);
    CHECK(m && m->meshes.size() == 1 && m->nodes.size() == 2 && m->nodes[1].name == "L");
    if (m && !m->meshes.empty()) {
        const assets::Mesh &mesh = m->meshes[0];
        float area = 0;
        bool up = true;
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const Vec3 a = mesh.vertices[mesh.indices[t]].position;
            const Vec3 n = cross(mesh.vertices[mesh.indices[t + 1]].position - a, mesh.vertices[mesh.indices[t + 2]].position - a);
            area += 0.5f * length(n);
            up = up && n.z > 0;
        }
        CHECK(mesh.indices.size() == 12 && near(area, 3) && up);
        CHECK(m->materials[mesh.material].doubleSided && near(m->materials[mesh.material].diffuse.x, 0.8f));
    }
    fs::remove(file);
}

// the fixed step of APP: whole steps, the rest waits, a slow frame does not run more than maxSteps
static void testFixedStep() {
    scene::FixedStep f(0.01f, 4);
    CHECK(f.advance(0.025f) == 2 && near(f.alpha(), 0.5f));
    CHECK(f.advance(0.005f) == 1 && near(f.alpha(), 0.0f));
    CHECK(f.advance(0.004f) == 0 && near(f.alpha(), 0.4f));
    CHECK(f.advance(1.0f) == 4 && f.alpha() <= 1.0f);
    f.reset();
    CHECK(f.advance(0.0f) == 0 && near(f.alpha(), 0.0f));
}

// Inventor: a NURBS surface of degree 1 (a square of 2), its texture coordinates made by a TextureCoordinatePlane
static void testInventorNurbs() {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "r4_tests_nurbs.iv";
    {
        std::ofstream out(file);
        out << "#Inventor V2.1 ascii\n\nSeparator {\n  TextureCoordinatePlane { directionS 0.5 0 0 directionT 0 0.5 0 }\n"
               "  Coordinate3 { point [ 0 0 0, 2 0 0, 0 2 0, 2 2 0 ] }\n"
               "  NurbsSurface { numUControlPoints 2 numVControlPoints 2 uKnotVector [ 0, 0, 1, 1 ] vKnotVector [ 0, 0, 1, 1 ] }\n}\n";
    }
    std::string err;
    auto m = assets::loadModel(file.string(), &err);
    CHECK(m && m->meshes.size() == 1);
    if (m && m->meshes.size() == 1) {
        const assets::Mesh &mesh = m->meshes[0];
        float area = 0;
        bool uv = true;
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const Vec3 a = mesh.vertices[mesh.indices[t]].position;
            area += 0.5f * length(cross(mesh.vertices[mesh.indices[t + 1]].position - a, mesh.vertices[mesh.indices[t + 2]].position - a));
        }
        for (const assets::Vertex &v : mesh.vertices) {
            uv = uv && near(v.uv.x, v.position.x * 0.5f) && near(v.uv.y, v.position.y * 0.5f);
        }
        CHECK(near(area, 4) && near(mesh.bounds.max.x, 2) && uv);
    }
    fs::remove(file);
}

// a binary Inventor 2.1 file: a Separator, a face set with its vertices in a VertexProperty
static void testInventorBinary() {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "r4_tests_bin.iv";
    std::string d = "#Inventor V2.1 binary  \n";
    auto u32 = [&](uint32_t v) {
        for (int k = 3; k >= 0; k--) {
            d += (char)(v >> (8 * k));
        }
    };
    auto str = [&](const std::string &t) {
        u32((uint32_t)t.size());
        d += t;
        while (d.size() % 4) {
            d += '\0';
        }
    };
    auto f32 = [&](float f) {
        uint32_t v;
        std::memcpy(&v, &f, 4);
        u32(v);
    };
    str("Separator");
    u32(2); // a group
    u32(0); // no field
    u32(1); // one child
    str("IndexedFaceSet");
    u32(0);
    u32(2);
    str("vertexProperty");
    str("VertexProperty");
    u32(0);
    u32(1);
    str("vertex");
    u32(4);
    for (float c : {0.f, 0.f, 0.f, 2.f, 0.f, 0.f, 2.f, 1.f, 0.f, 0.f, 1.f, 0.f}) {
        f32(c);
    }
    u32(0); // the flags of vertex
    u32(0); // the flags of vertexProperty
    str("coordIndex");
    u32(5);
    for (int i : {0, 1, 2, 3, -1}) {
        u32((uint32_t)i);
    }
    u32(0);
    {
        std::ofstream out(file, std::ios::binary);
        out << d;
    }
    std::string err;
    auto m = assets::loadModel(file.string(), &err);
    CHECK(m && m->meshes.size() == 1 && m->meshes[0].indices.size() == 6);
    if (m && !m->meshes.empty()) {
        CHECK(near(m->meshes[0].bounds.max.x, 2));
    }
    fs::remove(file);
}

// an older Designer's Workbench file (pitts.dwb): the color of a polygon an index in the color table, Y up at 0x80 of its header
static void testOldDWB() {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "r4_tests_old.dwb";
    std::vector<unsigned char> d;
    auto u16 = [&](unsigned v) {
        d.push_back((unsigned char)(v >> 8));
        d.push_back((unsigned char)v);
    };
    auto u32 = [&](uint32_t v) {
        u16(v >> 16);
        u16(v & 0xffff);
    };
    auto f32 = [&](float f) {
        uint32_t v;
        std::memcpy(&v, &f, 4);
        u32(v);
    };
    auto record = [&](unsigned op, unsigned len) {
        u16(op);
        u16(len);
        return d.size();
    };
    size_t h = record(0x1771, 0x88);
    d.resize(h + 0x88, 0);
    d[h + 1] = 9;    // the older header
    d[h + 0x81] = 2; // Y up
    record(0x1790, 12);
    for (unsigned c : {0u, 0u, 0u, 243u, 0u, 0u}) { // black, red
        u16(c);
    }
    size_t poly = record(0x1775, 76);
    d.resize(poly + 76, 0);
    d[poly + 3] = 0xff; // color 1, intensity 127
    d[poly + 5] = 3;
    d[poly + 0x10] = d[poly + 0x11] = 0xff; // no texture
    record(0x177a, 3 * 44);
    for (Vec3 p : {Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0)}) {
        u32(0);
        f32(p.x);
        f32(p.y);
        f32(p.z);
        for (int k = 0; k < 7; k++) {
            f32(0);
        }
    }
    {
        std::ofstream out(file, std::ios::binary);
        out.write((const char *)d.data(), (std::streamsize)d.size());
    }
    std::string err;
    auto m = assets::loadModel(file.string(), &err);
    CHECK(m && m->meshes.size() == 1 && m->meshes[0].indices.size() == 3);
    if (m && !m->meshes.empty()) {
        CHECK((m->meshes[0].vertices[0].color & 0xffffff) == 243u && (m->meshes[0].vertices[0].color >> 24) == 255u);
        // Y up: the point (0, 1, 0) of the file is up
        CHECK(near(transformPoint(m->nodes[0].local, Vec3(0, 1, 0)), axes::kUp));
    }
    fs::remove(file);
}

// Open Inventor: a concave face set used twice (DEF, USE), a material, a Rotor that turns what comes after it
static void testInventor() {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "r4_tests.iv";
    {
        std::ofstream out(file);
        out << "#Inventor V2.0 ascii\n\nSeparator {\n  Material { diffuseColor 1 0 0 }\n  DEF piece Separator {\n"
               "    Coordinate3 { point [ 0 0 0, 2 0 0, 2 1 0, 1 1 0, 1 2 0, 0 2 0 ] }\n"
               "    IndexedFaceSet { coordIndex [ 0, 1, 2, 3, 4, 5, -1 ] }\n  }\n"
               "  Translation { translation 5 0 0 }\n  Rotor { rotation 0 1 0 0 speed 0.25 }\n  USE piece\n  Cube { }\n}\n";
    }
    std::string err;
    auto m = assets::loadModel(file.string(), &err);
    CHECK(m && m->meshes.size() == 3 && m->animators.size() == 1);
    if (m && m->meshes.size() == 3 && m->animators.size() == 1) {
        for (int k = 0; k < 2; k++) {
            const assets::Mesh &mesh = m->meshes[k];
            float area = 0;
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                const Vec3 a = mesh.vertices[mesh.indices[t]].position;
                area += 0.5f * length(cross(mesh.vertices[mesh.indices[t + 1]].position - a, mesh.vertices[mesh.indices[t + 2]].position - a));
            }
            CHECK(mesh.indices.size() == 12 && near(area, 3));
        }
        CHECK(m->meshes[2].indices.size() == 36 && near(m->materials[m->meshes[2].material].diffuse.x, 1));
        const assets::Animator &a = m->animators[0];
        CHECK(a.kind == assets::Animator::Kind::ROTOR && a.node >= 0 && !m->nodes[a.node].meshes.empty() && m->nodes[a.node].meshes.back() == 2);
        // a quarter turn about Y after 1 second
        const Vec3 x = transformPoint(assets::animatorMatrix(a, 1), Vec3(1, 0, 0));
        CHECK(near(x.x, 0) && near(x.z, -1));
    }
    fs::remove(file);
}

// a switch with masks (OpenFlight): the value is a mask, the bit i shows the child i
static void testSwitchMasks() {
    scene::Switch sw;
    sw.setMasks({0x3fu, 0x3u, 0x0u}, 1); // a digit: 0, 1, blank
    sw.setValue(1);
    CHECK(sw.maskCount() == 3 && sw.isActive(0) && sw.isActive(1) && !sw.isActive(2));
    sw.setValue(0);
    CHECK(sw.isActive(5) && !sw.isActive(6));
    sw.setValue(2);
    CHECK(!sw.isActive(0));
    sw.setValue(7);
    CHECK(!sw.isActive(0));
    sw.setValue(scene::Switch::kAll);
    CHECK(sw.isActive(40));
}

static void testIsect() {
    auto cube = isectCube();
    CHECK(cube->triangles && cube->triangles->triangleCount() == 12);
    assets::Mesh lines;
    lines.primitive = assets::Primitive::LINES;
    lines.vertices.resize(2);
    lines.indices = {0, 1};
    CHECK(!scene::TriangleSet::fromMesh(lines));

    // a cube of side 2 at x = 5, under a group moved by y = 1
    auto root = scene::make<scene::Group>();
    auto group = scene::make<scene::Group>();
    group->setMatrix(translate({0, 1, 0}));
    root->addChild(group);
    auto a = isectGeode(cube, translate({5, 0, 0}) * scale({2, 2, 2}), "a");
    group->addChild(a);
    scene::Hit hit;
    CHECK(scene::intersect(*root, {{0, 1, 0}, {10, 1, 0}}, hit));
    CHECK(near(hit.point, {4, 1, 0}) && near(hit.normal, {-1, 0, 0}) && hit.front && near(hit.distance, 4) && hit.node == a.get());
    CHECK(hit.drawable == 0 && hit.instance == -1);
    std::vector<scene::Hit> all = scene::intersectAll(*root, {{0, 1, 0}, {10, 1, 0}});
    CHECK(all.size() == 2 && near(all[0].distance, 4) && near(all[1].distance, 6) && !all[1].front && near(all[1].normal, {-1, 0, 0}));
    CHECK(!scene::intersect(*root, {{0, 1, 0}, {3.9f, 1, 0}}, hit));
    CHECK(!scene::intersect(*root, {{0, 0, 0}, {10, 0, 0}}, hit) || hit.point.y >= 0); // y = 0 is the edge of the moved cube
    CHECK(!scene::intersect(*root, {{0, 3, 0}, {10, 3, 0}}, hit));
    // from inside: the back of the far face, its normal turned to the start
    CHECK(scene::intersect(*root, {{5, 1, 0}, {5, 1, 10}}, hit) && !hit.front && near(hit.point, {5, 1, 1}) && near(hit.normal, {0, 0, -1}));
    // a ray: the direction is made a unit vector
    CHECK(scene::intersect(*root, scene::ray({5, 1, 10}, {0, 0, -3}, 100), hit) && near(hit.distance, 9) && near(hit.normal, {0, 0, 1}));

    // SHOWN: the back of a one-sided face is not hit; of a double-sided one, it is
    auto oneSided = std::make_shared<render::MaterialInstance>();
    auto shown = isectGeode(cube, translate({5, 1, 0}) * scale({2, 2, 2}), "shown");
    std::static_pointer_cast<scene::Geode>(shown)->clearDrawables();
    std::static_pointer_cast<scene::Geode>(shown)->addDrawable({cube, oneSided});
    auto shownRoot = scene::make<scene::Group>();
    shownRoot->addChild(shown);
    CHECK(scene::intersect(*shownRoot, {{5, 1, 0}, {5, 1, 10}}, hit) && !hit.front);
    CHECK(!scene::intersect(*shownRoot, {{5, 1, 0}, {5, 1, 10}}, hit, ~0u, scene::Faces::SHOWN));
    CHECK(scene::intersect(*shownRoot, {{5, 1, 10}, {5, 1, 0}}, hit, ~0u, scene::Faces::SHOWN) && hit.front && near(hit.point, {5, 1, 1}));
    CHECK(scene::intersectAll(*shownRoot, {{5, 1, 10}, {5, 1, -10}}, ~0u, scene::Faces::SHOWN).size() == 1);
    // a mirror turns the faces, and the renderer draws the inside: SHOWN hits the far face
    shown->setMatrix(translate({5, 1, 0}) * scale({2, 2, -2}));
    CHECK(scene::intersect(*shownRoot, {{5, 1, 10}, {5, 1, -10}}, hit, ~0u, scene::Faces::SHOWN) && near(hit.point, {5, 1, -1}));
    oneSided->params.doubleSided = true;
    CHECK(scene::intersect(*shownRoot, {{5, 1, 0}, {5, 1, 10}}, hit, ~0u, scene::Faces::SHOWN));

    // the mask
    a->setIsectMask(2);
    CHECK(!scene::intersect(*root, {{0, 1, 0}, {10, 1, 0}}, hit, 1));
    CHECK(scene::intersect(*root, {{0, 1, 0}, {10, 1, 0}}, hit, 3));
    a->setIsectMask(0xffffffffu);

    // the nearest of two: a nearer cube at x = 2
    auto b = isectGeode(cube, translate({2, 1, 0}), "b");
    root->addChild(b);
    CHECK(scene::intersect(*root, {{0, 1, 0}, {10, 1, 0}}, hit) && hit.node == b.get() && near(hit.distance, 1.5f));
    CHECK(scene::intersectAll(*root, {{0, 1, 0}, {10, 1, 0}}).size() == 4);
    root->removeChild(b.get());

    // a switch: only its active children; a LOD: its first child
    auto sw = scene::make<scene::Switch>();
    sw->addChild(isectGeode(cube, translate({2, 1, 0}), "off"));
    sw->setValue(scene::Switch::kNone);
    root->addChild(sw);
    CHECK(scene::intersect(*root, {{0, 1, 0}, {10, 1, 0}}, hit) && hit.node == a.get());
    sw->setValue(0);
    CHECK(scene::intersect(*root, {{0, 1, 0}, {10, 1, 0}}, hit) && hit.node->name() == "off");
    root->removeChild(sw.get());
    auto lod = scene::make<scene::LOD>();
    lod->addChild(isectGeode(cube, translate({7, 1, 3}), "detailed"));
    lod->addChild(isectGeode(cube, translate({3, 1, 3}), "coarse"));
    lod->setRanges({0, 10, 100});
    root->addChild(lod);
    CHECK(scene::intersect(*root, {{0, 1, 3}, {10, 1, 3}}, hit) && hit.node->name() == "detailed");
    root->removeChild(lod.get());

    // an instancer: its instances, then its placements
    auto in = scene::make<scene::Instancer>();
    in->addLevel({{{cube, nullptr}, Mat4(1.0f)}});
    in->addInstance(translate({0, 20, 0}));
    std::vector<scene::Placement> placed(3);
    for (int i = 0; i < 3; i++) {
        placed[i].position = {(float)i * 300, 40, 0};
        placed[i].scale = 4;
        placed[i].scaleUp = 4;
    }
    in->setPlacements(placed);
    root->addChild(in);
    CHECK(scene::intersect(*root, {{0, 20, -5}, {0, 20, 5}}, hit) && hit.node == in.get() && hit.instance == 0 && near(hit.point, {0, 20, -0.5f}));
    CHECK(scene::intersect(*root, {{600, 40, -5}, {600, 40, 5}}, hit) && hit.instance == 3 && near(hit.point, {600, 40, -2}));
    CHECK(!scene::intersect(*root, {{150, 40, -5}, {150, 40, 5}}, hit));

    // the BVH gives what a test of each triangle gives: a ground of 2 x 60 x 60 triangles, segments in all directions
    assets::Mesh ground;
    const int n = 60;
    for (int y = 0; y <= n; y++) {
        for (int x = 0; x <= n; x++) {
            assets::Vertex v;
            v.position = {(float)x, (float)y, std::sin(x * 0.3f) * 2 + std::cos(y * 0.2f) * 3};
            ground.vertices.push_back(v);
        }
    }
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            uint32_t i = (uint32_t)(y * (n + 1) + x);
            ground.indices.insert(ground.indices.end(), {i, i + 1, i + n + 2, i, i + n + 2, i + n + 1});
        }
    }
    auto tris = scene::TriangleSet::fromMesh(ground);
    uint32_t seed = 12345;
    auto rnd = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return (float)(seed >> 8) / (float)(1u << 24);
    };
    int same = 0;
    int hits = 0;
    const int kSegments = 300;
    for (int k = 0; k < kSegments; k++) {
        Vec3 o{rnd() * 70 - 5, rnd() * 70 - 5, rnd() * 20 - 5};
        Vec3 d{rnd() * 40 - 20, rnd() * 40 - 20, rnd() * 30 - 20};
        float best = 2;
        for (uint32_t t = 0; t < tris->triangleCount(); t++) {
            std::vector<scene::TriangleSet::RawHit> one;
            scene::TriangleSet brute({tris->positions()[tris->indices()[t * 3]], tris->positions()[tris->indices()[t * 3 + 1]], tris->positions()[tris->indices()[t * 3 + 2]]}, {0, 1, 2});
            brute.all(o, d, 1, one);
            for (const auto &h : one) {
                best = std::min(best, h.t);
            }
        }
        float t = 2;
        uint32_t tri = 0;
        bool found = tris->nearest(o, d, 1, t, tri);
        hits += found;
        same += (found == (best <= 1)) && (!found || near(t, best, 1e-5f));
    }
    CHECK(same == kSegments && hits > 50);
}

static void testViewer() {
    using Mode = render::Viewer::Mode;
    auto cube = isectCube();
    // a ground of 100 x 100 at z = 0, a step of 0.3 at y in [5, 15], a wall of 3 m at y = 20
    auto root = scene::make<scene::Group>();
    root->addChild(isectGeode(cube, translate({0, 0, -0.5f}) * scale({100, 100, 1}), "ground"));
    root->addChild(isectGeode(cube, translate({0, 10, 0.15f}) * scale({100, 10, 0.3f}), "step"));
    root->addChild(isectGeode(cube, translate({0, 20.5f, 1.5f}) * scale({100, 1, 3}), "wall"));

    render::Viewer v;
    v.world = root.get();
    v.frame({{0, 0, 1}, 2}, 0, 0);
    CHECK(v.mode() == Mode::INSPECT && near(v.target(), {0, 0, 1}, 1e-3f) && near(v.heading(), 0) && near(v.pitch(), 0));
    // INSPECT turns about the target
    v.rotate(90, 0);
    CHECK(near(v.target(), {0, 0, 1}, 1e-3f) && near(v.heading(), -90, 1e-3f) && near(v.eye().x, -v.distance(), 1e-3f));
    const float d = v.distance();
    v.dolly(2);
    CHECK(v.distance() < d && near(v.target(), {0, 0, 1}, 1e-3f));
    v.home();
    CHECK(near(v.heading(), 0) && near(v.distance(), d, 1e-3f));
    // a pan moves the target in the plane of the view
    v.pan(0.5f, 0);
    CHECK(v.target().x < -0.1f && near(v.target().y, 0, 1e-3f) && near(v.target().z, 1, 1e-3f));
    v.home();

    // FLY turns about the eye
    v.setMode(Mode::FLY);
    const Vec3 eye = v.eye();
    v.rotate(30, -10);
    CHECK(near(v.eye(), eye) && near(v.heading(), -30, 1e-3f) && near(v.pitch(), 10, 1e-3f));
    v.rotate(0, -200);
    CHECK(v.pitch() <= 89.01f);
    // the ray at the center is the line of sight
    render::Camera camera;
    v.apply(camera, 1.5f);
    scene::Segment r = v.rayAt(0.5f, 0.5f, 10);
    CHECK(near(normalize(r.end - r.start), v.forward()) && near(r.start, v.eye()));
    // keys: forward at the speed
    v.place({0, 0, 5}, 0, 0);
    v.move({0, 1, 0});
    v.update(0.5f);
    v.move({0, 0, 0});
    CHECK(near(v.eye(), {0, v.speed * 0.5f, 5}, 1e-3f));

    // seek: half of the way to the point, looking at it, after the time of the seek
    v.place({0, 0, 5}, 0, 0);
    v.seekTo({0, 10, 5});
    CHECK(v.seeking());
    for (int i = 0; i < 30; i++) {
        v.update(0.05f);
    }
    CHECK(!v.seeking() && near(v.eye(), {0, 5, 5}, 1e-3f) && near(v.heading(), 0, 1e-2f));
    // seek with a ray: ISECT of the world, the ground under the eye
    v.place({0, 0, 5}, 0, -90);
    CHECK(v.seek(scene::ray(v.eye(), {0, 0, -1}, 100)));
    for (int i = 0; i < 30; i++) {
        v.update(0.05f);
    }
    CHECK(near(v.eye(), {0, 0, 2.5f}, 1e-3f));

    // WALK: on the ground, up the step, stopped by the wall
    v.setMode(Mode::WALK);
    v.place({0, 0, 10}, 0, 0);
    CHECK(near(v.eye().z, v.eyeHeight, 1e-3f));
    for (int i = 0; i < 100; i++) {
        v.step({0, 0.25f, 0});
        if (i == 30) {
            CHECK(near(v.eye().z, 0.3f + v.eyeHeight, 1e-3f)); // y 7.75: on the step
        }
    }
    CHECK(v.eye().y < 20 - v.bodyRadius + 0.01f && v.eye().y > 19 - v.bodyRadius && near(v.eye().z, v.eyeHeight, 1e-3f));
    // along the wall: x still moves
    const float x = v.eye().x;
    v.step({1, 0.25f, 0});
    CHECK(near(v.eye().x, x + 1, 1e-3f));
    // to INSPECT: the target is the point looked at (the wall)
    v.setMode(Mode::INSPECT);
    CHECK(near(v.target().y, 20, 1e-2f));
    // from INSPECT to WALK: on the ground at the target, looking ahead
    v.frame({{0, 10, 0}, 3}, 0, 40);
    v.setMode(Mode::WALK);
    CHECK(near(v.eye(), {0, 10, 0.3f + v.eyeHeight}, 1e-3f) && near(v.pitch(), 0, 1e-3f));

    // turnAbout keeps the pivot and turns the heading; the tracking space is under the eye, turned to the heading
    v.setMode(Mode::FLY);
    v.place({3, 0, 2}, 0, 0);
    v.turnAbout({3, 1, 2}, 90);
    CHECK(near(v.eye(), {4, 1, 2}, 1e-3f) && near(v.heading(), 90, 1e-3f));
    v.vrScale = 2;
    const Mat4 o = v.trackingOrigin();
    CHECK(near(transformPoint(o, {0, 0, 0}), v.eye() - axes::kUp * v.eyeHeight, 1e-3f));
    CHECK(near(normalize(transformVector(o, {0, 0, -1})), v.forward(), 1e-3f) && near(length(transformVector(o, {0, 1, 0})), 2, 1e-3f));
    v.teleport({10, 10, 0});
    CHECK(near(v.eye(), {10, 10, v.eyeHeight}, 1e-3f));
}

static void testCameraPath() {
    render::CameraPath p;
    std::string err;
    CHECK(!p.parse("line 0 0 0 1 1\n", &err) && err.find("line 1") != std::string::npos);
    CHECK(!p.parse("fly 1 2 3\n", &err) && err.find("unknown") != std::string::npos);
    // a square of 100 with fillets of 20, closed, as tour.path of perfly
    const char *square = "# a square\nspeed 10 100\nline 0 0 5 100 0 5\nfillet 20\nline 100 0 5 100 100 5\nfillet 20\n"
                         "line 100 100 5 0 100 5\nfillet 20\nline 0 100 5 0 0 5\nfillet 20\nclose\n";
    CHECK(p.parse(square, &err) && p.closed() && near(p.speed, 10) && near(p.acceleration, 100));
    // 4 sides of 100 - 2 * 20, 4 quarter circles of radius 20
    const float expect = 4 * 60 + 4 * (kPi * 0.5f * 20);
    CHECK(std::fabs(p.length() - expect) < 0.05f);
    Vec3 pt;
    Vec3 dir;
    p.sample(30, pt, dir);
    CHECK(near(pt, {50, 0, 5}, 1e-3f) && near(dir, {1, 0, 0}, 1e-3f));
    // the middle of the first arc: 20 from the corner along the bisector, minus the radius
    p.sample(80 + kPi * 0.25f * 20 - 20, pt, dir);
    const float k = 20 - 20 / std::sqrt(2.0f);
    CHECK(near(pt, {100 - k, k, 5}, 0.05f) && near(dir, normalize(Vec3{1, 1, 0}), 0.02f));
    // closed: the distance wraps
    p.sample(p.length() + 30, pt, dir);
    CHECK(near(pt, {50, 0, 5}, 1e-3f));
    // the speed grows with the acceleration, then the distance wraps
    float s = 0;
    float v = 0;
    p.advance(s, v, 0.05f);
    CHECK(near(v, 5) && near(s, 0.25f));
    for (int i = 0; i < 100; i++) {
        p.advance(s, v, 0.5f);
    }
    CHECK(near(v, 10) && s >= 0 && s < p.length());
    // waypoints: their speed, pitch and roll interpolated along the length; the speed follows them
    render::CameraPath w;
    w.setWaypoints({{{0, 0, 0}, 10, 0, 0}, {{100, 0, 0}, 30, -10, 20}, {{100, 100, 0}, 30, 0, 0}}, false);
    CHECK(w.hasWaypoints() && !w.closed() && near(w.length(), 200));
    render::CameraPath::Sample a = w.at(50);
    CHECK(near(a.point, {50, 0, 0}, 1e-3f) && near(a.speed, 20) && near(a.pitch, -5) && near(a.roll, 10));
    float ws = 50;
    float wv = 0;
    w.advance(ws, wv, 0.1f);
    CHECK(near(wv, 20) && near(ws, 52));
    w.setWaypoints({{{0, 0, 0}, 5}, {{10, 0, 0}, 5}, {{10, 10, 0}, 5}, {{0, 0, 0}, 5}}, true);
    CHECK(w.closed() && w.points().size() == 3 && std::fabs(w.length() - (20 + std::sqrt(200.0f))) < 1e-3f);
    // a wait of 2 s on the point at 10: s stops there, then goes on; a speed of 0 still reaches the point
    w.setWaypoints({{{0, 0, 0}, 50}, {{10, 0, 0}, 0, 0, 0, 2}, {{20, 0, 0}, 50}}, false);
    float pause = 0;
    ws = 0;
    w.advance(ws, wv, 0.5f, 1, &pause);
    CHECK(near(ws, 10) && near(pause, 2));
    w.advance(ws, wv, 1.5f, 1, &pause);
    CHECK(near(ws, 10) && wv == 0);
    w.advance(ws, wv, 1.0f, 1, &pause);
    w.advance(ws, wv, 0.1f, 1, &pause);
    CHECK(ws > 10);

    // open: no fillet at the ends, s stops at the end
    CHECK(p.parse("line 0 0 0 10 0 0\nfillet 5\nline 10 0 0 10 10 0\n", &err) && !p.closed());
    p.sample(1e6f, pt, dir);
    CHECK(near(pt, {10, 10, 0}, 1e-3f) && near(dir, {0, 1, 0}, 1e-3f));
}

static void testPfi() {
    // a Performer image of 2 x 2, RGB: the header of 13 words, the rows from the bottom
    std::vector<uint8_t> d;
    auto word = [&](uint32_t v) {
        for (int k = 3; k >= 0; k--) {
            d.push_back((uint8_t)(v >> (8 * k)));
        }
    };
    for (uint32_t v : {0xdb0fdb00u, 0u, 52u, 12u, 2u, 2u, 1u, 3u, 1u, 0u, 0u, 1u, 0u}) {
        word(v);
    }
    for (int i = 0; i < 12; i++) {
        d.push_back((uint8_t)(i * 10));
    }
    assets::Image img;
    std::string err;
    CHECK(assets::decodeImage(d.data(), d.size(), img, &err) && img.width == 2 && img.height == 2 && img.channels == 3);
    CHECK(img.pixels.size() == 12 && img.pixels[0] == 0 && img.pixels[3] == 30 && img.pixels[11] == 110);
    d.resize(60);
    CHECK(!assets::decodeImage(d.data(), d.size(), img, &err));
}

// an SGI image of dimension 2: one channel, its height kept
static void testSgiDimension2() {
    std::vector<uint8_t> d(512, 0);
    const uint16_t head[6] = {474, 0x0001, 2, 2, 3, 1}; // magic, verbatim and 1 byte, dimension, width, height, channels
    for (int i = 0; i < 6; i++) {
        d[2 * i] = (uint8_t)(head[i] >> 8);
        d[2 * i + 1] = (uint8_t)head[i];
    }
    d[2] = 0;
    d[3] = 1;
    for (int i = 0; i < 6; i++) {
        d.push_back((uint8_t)(i * 40));
    }
    assets::Image img;
    std::string err;
    CHECK(assets::decodeImage(d.data(), d.size(), img, &err) && img.width == 2 && img.height == 3 && img.channels == 1);
    CHECK(img.pixels.size() == 6 && img.pixels[5] == 200);
}

// the compressed OpenFlight (.cflt) is read as a .flt; an absolute path of a database is found by its end in a copied tree
static void testCfltAndPaths(const std::string &dir) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "r4_tests_db";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "hk" / "texture", ec);
    fs::create_directories(root / "hk" / "models", ec);
    fs::copy_file(dir + "/rgb2x2.rgb", root / "hk" / "texture" / "road.rgb", fs::copy_options::overwrite_existing, ec);
    fs::copy_file(dir + "/tri.flt", root / "hk" / "town.cflt", fs::copy_options::overwrite_existing, ec);
    const std::string hk = (root / "hk").string() + "/";
    CHECK(assets::findAsset(hk, "/DATABASE/hong_kong/texture/road.rgb") == hk + "texture/road.rgb");
    CHECK(assets::findAsset(hk + "models/", "/DATABASE/hong_kong/texture/road.rgb") == hk + "models/../texture/road.rgb");
    CHECK(assets::findAsset(hk, "/DATABASE/hong_kong/texture/none.rgb").empty());
    std::string err;
    auto m = assets::loadModel(hk + "town.cflt", &err);
    CHECK(m && !m->meshes.empty());
    fs::remove_all(root, ec);
}

// the aircraft files (.ad) and the configs of perfly (.perfly) are models
static void testPerflyFiles(const std::string &dir) {
    std::string err;
    auto tri = assets::loadModel(dir + "/tri.flt", &err);
    auto ad = assets::loadModel(dir + "/plane.ad", &err);
    CHECK(tri && ad);
    if (tri && ad) {
        // the part at its joint, the model turned from Z down to Z up, the store under the root
        for (size_t i = 0; i < tri->nodes.size(); i++) {
            if (tri->nodes[i].name == "g1") {
                CHECK(near(transformPoint(ad->nodes[i].local, {0, 0, 0}), transformPoint(tri->nodes[i].local, {0, 0, 0}) + Vec3{1, 2, 3}, 1e-5f));
            }
        }
        CHECK(near(transformPoint(ad->nodes[0].local, transformPoint(glm::inverse(tri->nodes[0].local), {0, 1, 1})), {0, -1, -1}, 1e-5f));
        CHECK(ad->meshes.size() == 2 * tri->meshes.size() && ad->materials.size() == 2 * tri->materials.size());
        const int store = (int)tri->nodes.size();
        CHECK((int)ad->nodes.size() == 2 * store && ad->nodes[store].name == "tri.flt");
        CHECK(std::find(ad->nodes[0].children.begin(), ad->nodes[0].children.end(), store) != ad->nodes[0].children.end());
        CHECK(near(transformPoint(ad->nodes[store].local, transformPoint(glm::inverse(tri->nodes[0].local), {0, 0, 0})), {4, 0, 0}, 1e-5f));
    }
    auto scene = assets::loadModel(dir + "/scene.perfly", &err);
    CHECK(scene != nullptr);
    if (!scene) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return;
    }
    // the model at the root, the place and the start as views
    CHECK(scene->nodes[0].name == "scene.perfly" && scene->nodes[1].name == "tri.flt");
    CHECK(scene->views.size() == 2);
    if (scene->views.size() == 2) {
        const assets::View &place = scene->views[0];
        CHECK(place.name == "Place" && near(place.eye, {4, 5, 6}) && near(place.heading, 30) && near(place.pitch, 10) && !place.start);
        const assets::View &start = scene->views[1];
        CHECK(start.start && start.walk && near(start.eye, {1, 2, 3}) && near(start.heading, 90));
    }
    // the vehicle: a route at the speed of its path, closed, its model at rest (X forward to Y forward, scale 2)
    CHECK(scene->routes.size() == 1);
    if (scene->routes.size() == 1) {
        const assets::Route &r = scene->routes[0];
        CHECK(r.name == "Car" && !r.host && r.closed && r.pathSpeed && near(r.acceleration, 100));
        CHECK(r.points.size() > 8 && near(r.points[0].speed, 10) && near(r.points[0].position, {20, 0, 5}, 1e-3f));
        CHECK(r.node > 0 && r.vehicle > 0 && scene->nodes[r.node].name == "Car" && scene->nodes[r.vehicle].name == "Car model");
        CHECK(near(transformPoint(scene->nodes[r.vehicle].local, {1, 0, 0}), {0, 2, 0}, 1e-5f));
        CHECK(!scene->nodes[r.vehicle].children.empty());
    }
    CHECK(scene->tethers.size() == 1 && scene->tethers[0].name == "Above" && near(scene->tethers[0].offset, {0, -10, 5}) && near(scene->tethers[0].hpr.y, -20));
    // the path of the vehicle, read by the camera path as by the loader
    render::CameraPath path;
    CHECK(path.load(dir + "/square.path", &err) && path.closed() && path.points().size() == scene->routes[0].points.size());
    CHECK(!assets::loadModel(dir + "/none.perfly", &err));
}

int main(int argc, char **argv) {
    std::string dir = argc > 1 ? argv[1] : "tests/data";
    testMath();
    testAxes();
    testUpscale();
    testPlacements();
    testBounds();
    testScene();
    testIsect();
    testSwitchMasks();
    testMarkSky();
    testSuperViewer();
    testInventor();
    testOldDWB();
    testInventorBinary();
    testInventorNurbs();
    testFixedStep();
    testViewer();
    testCameraPath();
    testPerflyFiles(dir);
    testPfi();
    testSgiDimension2();
    testCfltAndPaths(dir);
    testLoaders(dir);
    testLegacyFormats(dir);
    testStep2(dir);
    testAssimp(dir);
    testRaster();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
