// r4fly - the model viewer of R4nkine, heir of perfly.
//
//   r4fly [options] file ...
//     -size WxH        the window size (default 1280x800)
//     -wire            start in wireframe
//     -shadows         the shadows of the light on
//     -nogui           start without the GUI (F1 shows it)
//     -core            an OpenGL core context (always on macOS)
//     -post LIST       effects on the frame separated by commas: msaaN, fxaa, crt, scanlines, vignette, pixelN, grey, vga, ega, cga, handheld, amber
//     -scale S         the size of the GUI (Retina screens are already taken into account)
//     -frames N        quit after N frames
//     -snap file.ppm   save the last frame before quitting
//     -stats           print the statistics once a second
//     -view H,P,Z      the first view: heading, pitch of the eye above the center (degrees), zoom (2: twice closer)
//     -state MASK      the state of the models (their default otherwise)
//     -F dir:dir...    the folders where the textures and references are searched
//     -vr              the views in a headset, with OpenXR (Windows)
//     file.path        a path of the eye of perfly over the file before it (speed, line, fillet, close): t flies the tour
//     file.ad          an aircraft of the SGI flight demos: its model with its moving parts in place, Z up, and its stores
// The routes of an OpenFlight file of the SGI demos (*PF comments) are tours (HOST_RT) or traffic (a model on its route); its saved
// views (the eyepoints) are in the Camera panel.
//     -sound file.wav  a sound that turns about the models, heard from the camera (r4nkine_audio, OpenAL Soft)
//     -hrtf            with -sound: the HRTF of OpenAL Soft, for headphones
//
// The files are loaded side by side under one root. The view: the standard viewer (r4/render/viewer.h), INSPECT, WALK or FLY.
// Mouse and trackpad: left drag turns, Shift + left drag or the right button pans, Ctrl + left drag, the wheel or two fingers
// dolly, a double click goes to the point, a click selects the node under the pointer (ISECT), in the empty space deselects.
// Keys: F1 the GUI, m the next mode (Inspect, Walk, Fly), r or h reset, t the tour, v the headset on or off, Esc quit; in INSPECT: w wireframe,
// s statistics; in WALK and FLY: W A S D (Z Q S D on AZERTY) move, Space and C up and down, Shift runs, the arrows turn.
// In the headset (r4/xr/xr_viewer.h): the left stick moves, the right stick turns by steps, the right trigger teleports,
// the grips hold the models (INSPECT, FLY), X the next mode, B or Y reset.
#include "app.h"

#include "r4/ui/controls.h"

#ifdef R4FLY_XR
#include "r4/xr/xr.h"
#include "r4/xr/xr_viewer.h"
#endif

#ifdef R4FLY_AUDIO
#include "r4/audio/audio.h"
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace r4fly;

namespace r4fly {

bool savePPM(const char *path, int w, int h, const std::vector<uint8_t> &rgba) {
    FILE *f = std::fopen(path, "wb");
    if (!f) {
        return false;
    }
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            std::fwrite(&rgba[((size_t)y * w + x) * 4], 1, 3, f);
        }
    }
    std::fclose(f);
    return true;
}

} // namespace r4fly

namespace {

// the core context: 4.1 is the newest of macOS, 3.3 enough elsewhere
#ifdef __APPLE__
constexpr int kCoreMajor = 4;
constexpr int kCoreMinor = 1;
#else
constexpr int kCoreMajor = 3;
constexpr int kCoreMinor = 3;
#endif

void usage() {
    std::fprintf(stderr, "usage: r4fly [-size WxH] [-wire] [-shadows] [-core] [-scale S] [-post LIST] [-nogui] [-frames N] [-snap file.ppm] [-stats] [-view H,P,Z] "
                         "[-state MASK] [-F dirs] [-tour NAME] [-board] [-saved N] [-tether NAME] [-tetherview NAME] [-vr] [-sound file.wav] [-hrtf] file ...\n");
    std::exit(1);
}

void applyPostList(render::PostSettings &s, const std::string &list) {
    size_t p = 0;
    while (p < list.size()) {
        size_t c = list.find(',', p);
        if (c == std::string::npos) {
            c = list.size();
        }
        std::string w = list.substr(p, c - p);
        p = c + 1;
        auto palette = [&](int index) {
            const auto &presets = ui::palettePresets();
            s.quantize = true;
            s.palette = presets[index].palette;
            s.paletteSize = presets[index].size;
        };
        if (w.rfind("msaa", 0) == 0) {
            s.msaa = std::max(1, std::atoi(w.c_str() + 4));
        } else if (w == "fxaa") {
            s.fxaa = true;
        } else if (w == "crt") {
            s.scanlines = true;
            s.curvature = 0.08f;
            s.aberration = 1;
            s.vignette = 0.5f;
        } else if (w == "scanlines") {
            s.scanlines = true;
        } else if (w == "vignette") {
            s.vignette = 0.6f;
        } else if (w.rfind("pixel", 0) == 0) {
            s.pixelate = std::max(1, std::atoi(w.c_str() + 5));
        } else if (w == "grey") {
            s.saturation = 0;
        } else if (w == "vga") {
            palette(0);
        } else if (w == "ega") {
            palette(1);
        } else if (w == "cga") {
            palette(2);
        } else if (w == "handheld") {
            palette(3);
        } else if (w == "amber") {
            palette(4);
        } else {
            std::fprintf(stderr, "r4fly: -post: %s unknown\n", w.c_str());
        }
    }
}

// a path drawn over its file: a line, not hit by the clicks
std::shared_ptr<scene::Geode> makePathLine(render::Renderer &renderer, const render::CameraPath &path, const std::string &name, uint32_t color) {
    assets::Mesh m;
    m.name = name;
    m.primitive = assets::Primitive::LINES;
    const auto &pts = path.points();
    const size_t segs = path.closed() ? pts.size() : pts.size() - 1;
    for (size_t i = 0; i < segs; i++) {
        for (Vec3 p : {pts[i], pts[(i + 1) % pts.size()]}) {
            assets::Vertex v;
            v.position = p;
            v.color = color;
            m.indices.push_back((uint32_t)m.vertices.size());
            m.vertices.push_back(v);
        }
    }
    m.computeBounds();
    assets::Material mat;
    mat.name = "path";
    mat.shading = assets::Shading::UNLIT;
    mat.vertexColors = true;
    auto g = scene::make<scene::Geode>();
    g->setName(name);
    g->addDrawable({renderer.uploadMesh(m), renderer.createMaterial(mat)});
    g->setIsectMask(0);
    return g;
}

// a model on its path at s: on the point, turned to the direction (Y forward, Z up), with the roll of the route; backward: turned
// to the way it goes (a speed below 0)
Mat4 poseOn(const render::CameraPath &path, float s, bool backward = false) {
    render::CameraPath::Sample a = path.at(s);
    if (backward) {
        a.direction = -a.direction;
    }
    return translate(a.point) * rotate(radians(axes::headingOf(a.direction)), axes::kUp) * rotate(radians(axes::pitchOf(a.direction)), axes::kRight) * rotate(radians(a.roll), axes::kForward);
}

// a config of perfly over its model: the places of its menu Reposition (saved views), its vehicles on their paths (traffic that the
// eye can be tied to), its tether views
void applyPerfly(App &app, render::Renderer &renderer, const PerflyConfig &config, const scene::NodePtr &place, const scene::NodePtr &node) {
    const Mat4 toWorld = place->matrix() * node->matrix();
    for (const PerflyConfig::Location &l : config.locations) {
        SavedView sv;
        sv.name = l.name;
        sv.eye = transformPoint(toWorld, l.position);
        sv.heading = l.angles.x;
        sv.pitch = l.angles.y;
        app.views.push_back(sv);
    }
    std::string error;
    for (const PerflyConfig::Vehicle &v : config.vehicles) {
        Tour t;
        t.name = v.name;
        auto model = assets::loadModel(assets::findAsset(config.dir, v.model), &error);
        if (!model || !t.path.load(assets::findAsset(config.dir, v.path), &error) || t.path.empty()) {
            std::fprintf(stderr, "r4fly: vehicle %s: %s\n", v.name.c_str(), error.c_str());
            app.errors.push_back(v.name + ": " + error);
            continue;
        }
        // the frame of the path (the space of the model), the vehicle in it
        auto frame = scene::make<scene::Group>();
        frame->setName(v.name);
        frame->setMatrix(node->matrix());
        auto vehicle = scene::make<scene::Group>();
        vehicle->setName(v.name + " model");
        vehicle->addChild(renderer.upload(*model));
        frame->addChild(vehicle);
        place->addChild(frame);
        t.place = place;
        t.toPlace = node->matrix();
        t.vehicle = vehicle;
        t.vehicleRest = v.rest;
        t.traffic = true;
        t.line = makePathLine(renderer, t.path, t.name, 0xff3080ffu);
        t.line->setMatrix(t.toPlace);
        place->addChild(t.line);
        std::printf("r4fly: vehicle %s: %s on %s, %.0f units at %.0f a second\n", v.name.c_str(), v.model.c_str(), v.path.c_str(), t.path.length(), t.path.speed);
        app.traffic.push_back(std::move(t));
    }
    if (!config.tethers.empty()) {
        app.tetherViews = config.tethers;
    }
}

// a group SHADOW under n, its parent, and the matrix from the space of the children of n to that parent
bool findShadow(scene::Node &n, const Mat4 &m, scene::NodePtr &shadow, scene::Node *&parent, Mat4 &toParent) {
    for (const scene::NodePtr &c : n.children()) {
        std::string name = c->name();
        for (char &k : name) {
            k = (char)std::toupper((unsigned char)k);
        }
        if (name == "SHADOW") {
            shadow = c;
            parent = &n;
            toParent = m;
            return true;
        }
        if (findShadow(*c, m * c->matrix(), shadow, parent, toParent)) {
            return true;
        }
    }
    return false;
}

// the ISECT mask bit of the ground: the vehicles do not have it
constexpr uint32_t GROUND_ISECT = assets::ISECT_SOLID;

// the shadow flat on the ground under the model, turned to its heading; hidden when nothing is under it
// an aircraft of the SGI flight demos: its moving parts at their joints, the model turned from Z down to Z up
void placeAircraftParts(assets::Model &model, const AircraftConfig &ad) {
    for (const AircraftConfig::Part &part : ad.parts) {
        bool found = false;
        for (assets::Node &n : model.nodes) {
            if (n.name == part.node) {
                n.local = translate(part.joint) * n.local;
                found = true;
            }
        }
        if (!found) {
            std::fprintf(stderr, "r4fly: %s: no node %s\n", ad.model.c_str(), part.node.c_str());
        }
    }
    if (!model.nodes.empty()) {
        model.nodes[0].local = rotate(radians(180.0f), Vec3{1, 0, 0}) * model.nodes[0].local;
    }
}

// its stores: a model at each hardpoint, in the frame of the model (under its root node)
void addAircraftStores(render::Renderer &renderer, const scene::NodePtr &node, const AircraftConfig &ad) {
    std::map<std::string, std::shared_ptr<assets::Model>> models;
    for (const AircraftConfig::Store &store : ad.stores) {
        auto it = models.find(store.model);
        if (it == models.end()) {
            const std::string path = assets::findAsset(ad.dir, store.model);
            std::string error;
            std::shared_ptr<assets::Model> m = path.empty() ? nullptr : assets::loadModel(path, &error);
            if (!m) {
                std::fprintf(stderr, "r4fly: %s: the store %s %s\n", ad.model.c_str(), store.model.c_str(), path.empty() ? "not found" : error.c_str());
            }
            it = models.emplace(store.model, m).first;
        }
        if (it->second) {
            auto place = scene::make<scene::Group>();
            place->setName(store.model);
            place->setMatrix(translate(store.position));
            place->addChild(renderer.upload(*it->second));
            node->addChild(place);
        }
    }
}

// the zones of the SGI demos, as cperfly before its culling: a group of SWITCH_ON is drawn only while the eye is in its volume, a
// group of SWITCH_OFF only while it is out; a group not drawn is not hit by the queries either
void updateZones(App &app, Vec3 eye) {
    for (App::ZoneState &z : app.zones) {
        const bool in = z.zone.contains(transformPoint(z.fromWorld, eye));
        const bool shown = in == z.zone.switchOn;
        z.group->setMask(shown ? z.mask : 0u);
        z.group->setIsectMask(shown ? z.isectMask : 0u);
    }
}

void placeShadow(App &app, Tour &t) {
    if (!t.shadow) {
        return;
    }
    const Mat4 frame = t.toWorld() * t.vehicle->matrix() * t.toShadow;
    const float s = maxScale(frame);
    const Vec3 up = axes::kUp;
    const Vec3 o = transformPoint(frame, Vec3(0.0f));
    scene::Hit hit;
    if (s <= 0 || !scene::intersect(*app.models, {o, o - up * (20000 * s)}, hit, GROUND_ISECT)) {
        t.shadow->setMask(0);
        return;
    }
    Vec3 f = transformVector(frame, Vec3(0, 1, 0));
    f -= up * dot(f, up);
    f = length(f) > 1e-9f ? normalize(f) : axes::kForward;
    Mat4 w(1.0f);
    w[0] = Vec4(cross(f, up) * s, 0);
    w[1] = Vec4(f * s, 0);
    w[2] = Vec4(up * s, 0);
    // the shadow of the model lies under its wheels: there on the ground, 0.3 units over it
    const float low = t.shadow->children()[0]->bounds().center.z;
    w[3] = Vec4(hit.point + up * (s * (0.3f - low)), 1);
    t.shadow->setMatrix(inverse(t.place->matrix()) * w);
    t.shadow->setMask(0xffffffffu);
}

// the traffic moves; the selected tour moves and carries the eye: on board (with the pitch and the roll of the route) or behind
// its model; the models of the other tours wait where their tour is
void updateTours(App &app, float dt) {
    for (Tour &t : app.traffic) {
        if (app.moveTraffic) {
            t.path.advance(t.distance, t.speed, dt, app.tourScale, &t.pause);
        }
        t.vehicle->setMatrix(poseOn(t.path, t.distance, t.speed < 0) * t.vehicleRest);
        placeShadow(app, t);
    }
    // the eye tied to a model of the traffic: a tether view in the frame of its path, else behind it, looking at it
    if (app.tether >= 0 && app.tether < (int)app.traffic.size() && !app.touring) {
        const Tour &t = app.traffic[app.tether];
        const Mat4 frame = t.toWorld() * poseOn(t.path, t.distance, t.speed < 0);
        if (app.tetherView >= 0 && app.tetherView < (int)app.tetherViews.size()) {
            const TetherView &tv = app.tetherViews[app.tetherView];
            const Vec3 look = normalize(transformVector(frame, transformVector(hprMatrix(tv.hpr), axes::kForward)));
            app.viewer.setEye(transformPoint(frame, tv.offset));
            app.viewer.setAngles(axes::headingOf(look), std::clamp(axes::pitchOf(look), -89.0f, 89.0f), 0);
        } else {
            const Mat4 world = t.toWorld();
            const Vec3 p = transformPoint(frame, Vec3(0.0f));
            const Vec3 d = normalize(transformVector(frame, axes::kForward));
            const float r = std::max(t.vehicle->bounds().radius * maxScale(world), 1e-6f);
            const Vec3 eye = p - d * (r * 2.2f) + axes::kUp * (r * 0.6f);
            const Vec3 look = normalize(p - eye);
            app.viewer.setEye(eye);
            app.viewer.setAngles(axes::headingOf(look), axes::pitchOf(look), 0);
        }
    }
    for (size_t i = 0; i < app.tours.size(); i++) {
        Tour &t = app.tours[i];
        const bool active = app.touring && (int)i == app.tour;
        if (active) {
            t.path.advance(t.distance, t.speed, dt, app.tourScale, &t.pause);
            // an open route: at its end, or stopped there, it starts again 2 s later
            if (!t.path.closed() && (t.distance >= t.path.length() - 1e-3f || t.speed < 1e-3f)) {
                t.stopped += dt;
                if (t.stopped > 2) {
                    t.distance = 0;
                    t.stopped = 0;
                }
            } else {
                t.stopped = 0;
            }
        }
        if (t.vehicle) {
            t.vehicle->setMatrix(poseOn(t.path, t.distance, t.speed < 0) * t.vehicleRest);
            // on board, the model is not seen from the inside
            t.vehicle->setMask(active && !app.chase ? 0 : 0xffffffffu);
            placeShadow(app, t);
        }
        if (!active) {
            continue;
        }
        const Mat4 world = t.toWorld();
        const render::CameraPath::Sample a = t.path.at(t.distance);
        const Vec3 p = transformPoint(world, a.point);
        const Vec3 d = normalize(transformVector(world, a.direction));
        if (t.vehicle && app.chase) {
            // behind and above the model, looking at it
            const float r = std::max(t.vehicle->bounds().radius * maxScale(world), 1e-6f);
            const Vec3 eye = p - d * (r * 2.2f) + axes::kUp * (r * 0.5f);
            const Vec3 look = normalize(p + axes::kUp * (r * 0.15f) - eye);
            app.viewer.setEye(eye);
            app.viewer.setAngles(axes::headingOf(look), axes::pitchOf(look), 0);
        } else {
            app.viewer.setEye(p);
            const Vec3 target = t.path.hasWaypoints() ? Vec3(axes::headingOf(d), a.pitch, a.roll) : Vec3(axes::headingOf(d), axes::pitchOf(d), 0);
            if (!t.hasAngles || t.smoothTime <= 0) {
                t.angles = target;
                t.hasAngles = true;
            } else {
                // the delay of the route: each angle goes to its target, the heading by the short way
                const float k = 1 - std::exp(-dt / t.smoothTime);
                Vec3 delta = target - t.angles;
                delta.x -= 360 * std::round(delta.x / 360);
                t.angles += delta * k;
            }
            app.viewer.setAngles(t.angles.x, t.angles.y, t.angles.z);
        }
    }
}

#ifdef R4FLY_XR
// from a to b: the Y axis of a mesh made from (0, 0, 0) to (0, 1, 0)
Mat4 segmentMatrix(Vec3 a, Vec3 b) {
    const Vec3 y = b - a;
    const Vec3 d = length(y) > 0 ? normalize(y) : axes::kForward;
    Vec3 x = cross(d, axes::kUp);
    x = length(x) > 1e-4f ? normalize(x) : axes::kRight;
    Mat4 m(1.0f);
    m[0] = Vec4(x, 0);
    m[1] = Vec4(y, 0);
    m[2] = Vec4(cross(x, d), 0);
    m[3] = Vec4(a, 1);
    return m;
}

// the ray of the teleport: a line from (0, 0, 0) to (0, 1, 0)
std::shared_ptr<scene::Geode> makeAimLine(render::Renderer &renderer) {
    assets::Mesh m;
    m.name = "aim";
    m.primitive = assets::Primitive::LINES;
    for (float y : {0.0f, 1.0f}) {
        assets::Vertex v;
        v.position = {0, y, 0};
        v.color = 0xff40e0ffu;
        m.indices.push_back((uint32_t)m.vertices.size());
        m.vertices.push_back(v);
    }
    m.computeBounds();
    assets::Material mat;
    mat.name = "aim";
    mat.shading = assets::Shading::UNLIT;
    mat.vertexColors = true;
    auto g = scene::make<scene::Geode>();
    g->setName("aim line");
    g->addDrawable({renderer.uploadMesh(m), renderer.createMaterial(mat)});
    return g;
}

// a controller: its ray (half a meter along -Z) and a small cross, in the axes of OpenXR
std::shared_ptr<scene::Geode> makeHandMarker(render::Renderer &renderer) {
    assets::Mesh m;
    m.name = "hand";
    m.primitive = assets::Primitive::LINES;
    auto line = [&](Vec3 a, Vec3 b, uint32_t color) {
        for (Vec3 p : {a, b}) {
            assets::Vertex v;
            v.position = p;
            v.color = color;
            m.indices.push_back((uint32_t)m.vertices.size());
            m.vertices.push_back(v);
        }
    };
    const float k = 0.03f;
    line({0, 0, 0}, {0, 0, -0.5f}, 0xffffffffu);
    line({-k, 0, 0}, {k, 0, 0}, 0xff4040ffu);
    line({0, -k, 0}, {0, k, 0}, 0xff40ff40u);
    line({0, 0, -k}, {0, 0, k}, 0xffff4040u);
    m.computeBounds();
    assets::Material mat;
    mat.name = "hand";
    mat.shading = assets::Shading::UNLIT;
    mat.vertexColors = true;
    auto g = scene::make<scene::Geode>();
    g->setName("hand marker");
    g->addDrawable({renderer.uploadMesh(m), renderer.createMaterial(mat)});
    return g;
}
#endif

double now() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void push(std::deque<float> &d, float v) {
    d.push_back(v);
    while (d.size() > 240) {
        d.pop_front();
    }
}

} // namespace

int main(int argc, char **argv) {
    App app;
    int width = 1280;
    int height = 800;
    int frames = -1;
    bool wire = false;
    bool shadows = false;
    float uiScale = 1;
    std::string postList;
#ifdef __APPLE__
    bool core = true;
#else
    bool core = false;
#endif
    const char *snap = nullptr;
    long state = -1;
    std::string tourName;       // the tour to fly at the start
    int savedView = 0;          // the saved view to show at the start, from 1
    std::string tetherName;     // the model of the traffic the eye is tied to at the start
    std::string tetherViewName; // and its tether view
    bool vr = false;
    std::string soundFile;
    bool hrtf = false;
    std::unique_ptr<PerflyConfig> perfly;           // a .perfly on the command line
    std::string perflyModel;                        // its first model, where its positions are
    std::map<std::string, AircraftConfig> aircraft; // the .ad files, by the path of their model
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-size" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%dx%d", &width, &height) != 2) {
                usage();
            }
        } else if (a == "-wire") {
            wire = true;
        } else if (a == "-shadows") {
            shadows = true;
        } else if (a == "-scale" && i + 1 < argc) {
            uiScale = std::max(0.5f, (float)std::atof(argv[++i]));
        } else if (a == "-post" && i + 1 < argc) {
            postList = argv[++i];
        } else if (a == "-core") {
            core = true;
        } else if (a == "-nogui") {
            app.showGui = false;
        } else if (a == "-frames" && i + 1 < argc) {
            frames = std::atoi(argv[++i]);
        } else if (a == "-snap" && i + 1 < argc) {
            snap = argv[++i];
        } else if (a == "-view" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%f,%f,%f", &app.viewH, &app.viewP, &app.viewZ) < 2) {
                usage();
            }
        } else if (a == "-tour" && i + 1 < argc) {
            tourName = argv[++i];
        } else if (a == "-tether" && i + 1 < argc) {
            tetherName = argv[++i];
        } else if (a == "-tetherview" && i + 1 < argc) {
            tetherViewName = argv[++i];
        } else if (a == "-board") {
            app.chase = false;
        } else if (a == "-saved" && i + 1 < argc) {
            savedView = std::atoi(argv[++i]);
        } else if (a == "-state" && i + 1 < argc) {
            state = std::strtol(argv[++i], nullptr, 0);
        } else if (a == "-F" && i + 1 < argc) {
            std::string list = argv[++i];
            size_t p = 0;
            while (p <= list.size()) {
                size_t c = list.find(':', p);
                if (c == std::string::npos) {
                    c = list.size();
                }
                assets::addSearchPath(list.substr(p, c - p));
                p = c + 1;
            }
        } else if (a == "-vr") {
            vr = true;
        } else if (a == "-sound" && i + 1 < argc) {
            soundFile = argv[++i];
        } else if (a == "-hrtf") {
            hrtf = true;
        } else if (a == "-stats") {
            app.printStats = true;
        } else if (!a.empty() && a[0] == '-') {
            usage();
        } else if (a.size() > 7 && a.compare(a.size() - 7, 7, ".perfly") == 0) {
            // a config of perfly: its search paths, its models, and the rest once they are loaded
            perfly = std::make_unique<PerflyConfig>();
            std::string perflyError;
            if (!loadPerflyConfig(a, *perfly, &perflyError)) {
                std::fprintf(stderr, "r4fly: %s\n", perflyError.c_str());
                return 1;
            }
            for (const std::string &dir : perfly->searchPaths) {
                assets::addSearchPath(dir);
            }
            perflyModel = assets::findAsset(perfly->dir, perfly->models[0]);
            for (const std::string &m : perfly->models) {
                files.push_back(assets::findAsset(perfly->dir, m));
            }
        } else if (a.size() > 3 && a.compare(a.size() - 3, 3, ".ad") == 0) {
            AircraftConfig ad;
            std::string adError;
            if (!loadAircraftConfig(a, ad, &adError)) {
                std::fprintf(stderr, "r4fly: %s\n", adError.c_str());
                return 1;
            }
            std::string model = assets::findAsset(ad.dir, ad.model);
            if (model.empty()) {
                std::fprintf(stderr, "r4fly: %s: %s not found\n", a.c_str(), ad.model.c_str());
                return 1;
            }
            aircraft[model] = ad;
            files.push_back(model);
        } else {
            files.push_back(a);
        }
    }
    if (files.empty()) {
        usage();
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "r4fly: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GLContext context = nullptr;
    for (int attempt = core ? 1 : 0; attempt < 2 && !context; attempt++) {
        bool coreProfile = attempt == 1;
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, coreProfile ? kCoreMajor : 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, coreProfile ? kCoreMinor : 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, coreProfile ? SDL_GL_CONTEXT_PROFILE_CORE : SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, coreProfile ? SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG : 0);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        if (app.window) {
            SDL_DestroyWindow(app.window);
        }
        app.window = SDL_CreateWindow("r4fly", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        if (!app.window) {
            std::fprintf(stderr, "r4fly: %s\n", SDL_GetError());
            return 1;
        }
        context = SDL_GL_CreateContext(app.window);
    }
    if (!context) {
        std::fprintf(stderr, "r4fly: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_MakeCurrent(app.window, context);
    SDL_GL_SetSwapInterval(1);

    std::string error;
    app.device = gpu::createGLDevice(
        [](const char *n) {
            return SDL_GL_GetProcAddress(n);
        },
        &error);
    if (!app.device) {
        std::fprintf(stderr, "r4fly: %s\n", error.c_str());
        return 1;
    }
    std::printf("r4fly: %s\n", app.device->name());
    app.renderer = std::make_unique<render::Renderer>(*app.device);
    app.post = std::make_unique<render::PostProcess>(*app.device);
    applyPostList(app.post->settings, postList);
    if (!app.renderer->error().empty()) {
        std::fprintf(stderr, "r4fly: %s\n", app.renderer->error().c_str());
        return 1;
    }
    render::Renderer &renderer = *app.renderer;
    renderer.setWireframe(wire);
    renderer.options().shadows = shadows;

    app.top = scene::make<scene::Group>();
    app.top->setName("top");
    app.models = scene::make<scene::Group>();
    app.models->setName("root");
    app.top->addChild(app.models);
    float x = 0;
    // a .path goes over the file before it, or over the first one
    std::vector<std::pair<std::string, int>> pathFiles;
    for (const std::string &f : files) {
        if (f.size() > 5 && f.compare(f.size() - 5, 5, ".path") == 0) {
            pathFiles.push_back({f, (int)app.files.size() - 1});
            continue;
        }
        auto model = assets::loadModel(f, &error);
        if (!model) {
            std::fprintf(stderr, "r4fly: %s\n", error.c_str());
            app.errors.push_back(f.substr(f.find_last_of("/\\") + 1) + ": " + error);
            continue;
        }
        const auto ad = aircraft.find(f);
        if (ad != aircraft.end()) {
            placeAircraftParts(*model, ad->second);
        }
        std::vector<scene::NodePtr> nodes;
        if (int skies = assets::markSky(*model)) {
            std::printf("r4fly: %s: %d materials of the sky: unlit, no shadows\n", f.c_str(), skies);
        }
        scene::NodePtr node = renderer.upload(*model, &nodes);
        for (const assets::Animator &an : model->animators) {
            if (an.node >= 0 && an.node < (int)nodes.size() && nodes[an.node]) {
                app.animated.push_back({nodes[an.node], an});
            }
        }
        if (ad != aircraft.end()) {
            addAircraftStores(renderer, node, ad->second);
        }
        if (state >= 0) {
            node->setStateFilter((uint32_t)state);
        }
        Sphere s = node->bounds();
        LoadedFile lf;
        lf.path = f;
        lf.model = model;
        lf.node = node;
        for (const auto &m : model->meshes) {
            switch (m.primitive) {
            case assets::Primitive::TRIANGLES:
                lf.triangles += m.indices.size() / 3;
                break;
            case assets::Primitive::LINES:
                lf.lines += m.indices.size() / 2;
                break;
            case assets::Primitive::POINTS:
                lf.points += m.indices.size();
                break;
            }
        }
        std::printf("r4fly: %s: %zu meshes, %zu triangles, %zu lines, %zu points, %zu materials, %zu images\n", f.c_str(), model->meshes.size(), lf.triangles, lf.lines, lf.points, model->materials.size(), model->images.size());
        auto place = scene::make<scene::Group>();
        place->setName(f);
        if (!s.empty()) {
            float k = 1.0f / std::max(s.radius, 1e-6f);
            place->setMatrix(translate({x + 1, 0, 0}) * scale({k, k, k}) * translate(-s.center));
            if (app.files.empty()) {
                app.meter = k;
            }
        }
        place->addChild(node);
        app.models->addChild(place);
        lf.place = place;
        for (const assets::Zone &z : model->zones) {
            if (z.node >= 0 && z.node < (int)nodes.size() && nodes[z.node]) {
                App::ZoneState zs;
                zs.group = nodes[z.node];
                zs.zone = z;
                zs.fromWorld = glm::inverse(place->matrix() * z.toModel);
                zs.mask = zs.group->mask();
                zs.isectMask = zs.group->isectMask();
                app.zones.push_back(zs);
            }
        }
        if (!model->zones.empty()) {
            std::printf("r4fly: %s: %zu zones (*PF ZONE_ABOX, ZONE_GBOX)\n", f.c_str(), model->zones.size());
        }
        // the routes of the SGI demos: the tours of the eye (HOST_RT), the traffic (a model on a route of its own)
        for (const assets::Route &r : model->routes) {
            if (r.points.size() < 2 || (!r.host && r.vehicle < 0)) {
                continue;
            }
            Tour t;
            t.name = r.name.empty() ? "route" : r.name;
            std::vector<render::CameraPath::Waypoint> wp;
            for (const assets::RoutePoint &p : r.points) {
                wp.push_back({p.position, p.speed, p.pitch, p.roll, p.wait});
            }
            t.path.setWaypoints(wp, r.closed);
            t.place = place;
            t.toPlace = r.toModel;
            t.start = r.start;
            t.smoothTime = r.smoothTime;
            if (r.vehicle >= 0 && r.vehicle < (int)nodes.size()) {
                t.vehicle = nodes[r.vehicle];
                t.vehicleRest = t.vehicle->matrix();
            }
            t.traffic = !r.host;
            t.line = makePathLine(renderer, t.path, t.name, t.traffic ? 0xff3080ffu : 0xff30d0ffu);
            t.line->setMatrix(t.toPlace);
            place->addChild(t.line);
            std::printf("r4fly: %s: %s of %.0f units, %zu points, %s%s%s\n", f.c_str(), t.name.c_str(), t.path.length(), r.points.size(), t.traffic ? "traffic" : "a tour", t.vehicle ? " with a model" : "", t.start ? ", the start" : "");
            if (t.start && !t.traffic) {
                app.tour = (int)app.tours.size();
            }
            (t.traffic ? app.traffic : app.tours).push_back(std::move(t));
        }
        // the views saved in the file
        const Mat4 toWorld = place->matrix() * node->matrix();
        for (const assets::View &v : model->views) {
            SavedView sv;
            sv.name = files.size() > 1 ? f.substr(f.find_last_of("/\\") + 1) + ": " + v.name : v.name;
            sv.eye = transformPoint(toWorld, v.eye);
            sv.heading = v.heading;
            sv.pitch = v.pitch;
            app.views.push_back(sv);
        }
        if (perfly && f == perflyModel) {
            applyPerfly(app, renderer, *perfly, place, node);
        }
        x += 2.2f;
        app.files.push_back(std::move(lf));
    }

    for (const auto &pf : pathFiles) {
        Tour t;
        t.name = pf.first.substr(pf.first.find_last_of("/\\") + 1);
        if (app.files.empty() || !t.path.load(pf.first, &error) || t.path.empty()) {
            const std::string why = app.files.empty() ? "no model for the path" : error;
            std::fprintf(stderr, "r4fly: %s\n", why.c_str());
            app.errors.push_back(t.name + ": " + why);
            continue;
        }
        t.place = app.files[pf.second < 0 ? 0 : pf.second].place;
        t.line = makePathLine(renderer, t.path, t.name, 0xff30d0ffu);
        t.place->addChild(t.line);
        std::printf("r4fly: %s: a tour of %.0f units, %s, at %.0f units a second\n", t.name.c_str(), t.path.length(), t.path.closed() ? "closed" : "open", t.path.speed);
        app.tours.push_back(std::move(t));
    }

    // the vehicles: not the ground of the shadows; their SHADOW groups taken out of the models (shared by the vehicles of the same
    // file) and put on the ground under each vehicle
    std::vector<std::pair<scene::Node *, scene::Node *>> takenOut;
    for (auto *list : {&app.tours, &app.traffic}) {
        for (Tour &t : *list) {
            if (!t.vehicle) {
                continue;
            }
            t.vehicle->setIsectMask(~GROUND_ISECT);
            scene::NodePtr shadow;
            scene::Node *parent = nullptr;
            if (!findShadow(*t.vehicle, Mat4(1.0f), shadow, parent, t.toShadow)) {
                continue;
            }
            t.shadow = scene::make<scene::Group>();
            t.shadow->setName(t.name + " shadow");
            t.shadow->addChild(shadow);
            t.shadow->setIsectMask(0);
            t.place->addChild(t.shadow);
            takenOut.push_back({parent, shadow.get()});
        }
    }
    for (auto [parent, shadow] : takenOut) {
        parent->removeChild(shadow);
    }

    app.boundsMarker = makeBoundsMarker(renderer);
    app.boundsMarker->setMask(0);
    app.top->addChild(app.boundsMarker);

#ifdef R4FLY_AUDIO
    // a sound that turns about the models in 8 s, on a circle of twice their radius; destroyed before its context
    std::unique_ptr<audio::Context> sound;
    std::shared_ptr<audio::SoundSource> soundNode;
    const Sphere soundAround = app.models->bounds();
    if (!soundFile.empty()) {
        audio::Settings as;
        as.hrtf = hrtf;
        sound = audio::Context::create(as, &error);
        std::shared_ptr<audio::Sound> wav = sound ? audio::loadWAV(soundFile, &error) : nullptr;
        if (!wav) {
            std::fprintf(stderr, "r4fly: -sound: %s\n", error.c_str());
        } else {
            if (wav->channels() != 1) {
                std::fprintf(stderr, "r4fly: -sound: %s is stereo: it has no place in space\n", soundFile.c_str());
            }
            soundNode = std::make_shared<audio::SoundSource>(sound->createSource(wav));
            soundNode->setName("sound");
            soundNode->source().loop = true;
            soundNode->source().referenceDistance = std::max(soundAround.radius, 0.1f);
            soundNode->source().play();
            app.top->addChild(soundNode);
            std::printf("r4fly: %s on %s%s\n", soundFile.c_str(), sound->deviceName().c_str(), sound->hrtf() ? ", HRTF" : "");
        }
    }
    double lastSound = now();
#else
    if (!soundFile.empty()) {
        std::fprintf(stderr, "r4fly: built without r4nkine_audio, no -sound\n");
    }
    (void)hrtf;
#endif

    app.resetView();
    // the start of a config of perfly: its position and angles (-p, -e), on the ground in drive (-d)
    if (perfly && perfly->hasPosition && !app.files.empty()) {
        const LoadedFile &first = app.files[0];
        const Vec3 eye = transformPoint(first.place->matrix() * first.node->matrix(), perfly->position);
        app.viewer.setMode(perfly->drive ? render::Viewer::Mode::WALK : render::Viewer::Mode::FLY);
        app.viewer.place(eye, perfly->angles.x, perfly->angles.y);
    }
    for (size_t i = 0; i < app.tours.size(); ++i) {
        if (app.tours[i].name == tourName) {
            app.tour = (int)i;
            app.playTour(true);
        }
    }
    if (savedView > 0 && savedView <= (int)app.views.size()) {
        app.showView(app.views[savedView - 1]);
    }
    for (size_t i = 0; i < app.traffic.size(); ++i) {
        if (app.traffic[i].name == tetherName) {
            app.tether = (int)i;
            app.viewer.setMode(render::Viewer::Mode::FLY);
        }
    }
    for (size_t i = 0; i < app.tetherViews.size(); ++i) {
        if (app.tetherViews[i].name == tetherViewName) {
            app.tetherView = (int)i;
        }
    }
    app.viewInput.modeKey = SDL_SCANCODE_M; // v: the headset
    app.ui = std::make_unique<ui::Context>(*app.device);

#ifdef R4FLY_XR
    std::unique_ptr<xr::Session> headset;
    // the controllers on the viewer
    xr::ViewerControls vrControls;
    double lastMove = now();
    std::shared_ptr<scene::Geode> hands[xr::kHands];
    for (auto &hand : hands) {
        hand = makeHandMarker(renderer);
        hand->setMask(0);
        hand->setIsectMask(0);
        app.top->addChild(hand);
    }
    auto aimLine = makeAimLine(renderer);
    aimLine->setMask(0);
    aimLine->setIsectMask(0);
    app.top->addChild(aimLine);
    auto startVR = [&]() {
        xr::Settings xs;
        xs.appName = "r4fly";
        headset = xr::Session::create(*app.device, xs, &error);
        if (!headset) {
            std::fprintf(stderr, "r4fly: VR: %s\n", error.c_str());
            return;
        }
        std::printf("r4fly: VR: %s, %s, %d eyes of %dx%d\n", headset->runtimeName().c_str(), headset->systemName().c_str(), headset->eyeCount(), headset->eye(0).width, headset->eye(0).height);
        // the headset gives the pace: the window does not wait for the screen
        SDL_GL_SetSwapInterval(0);
    };
    auto stopVR = [&]() {
        headset.reset();
        for (auto &hand : hands) {
            hand->setMask(0);
        }
        aimLine->setMask(0);
        SDL_GL_SetSwapInterval(app.vsync ? 1 : 0);
    };
    if (vr) {
        startVR();
    }
#else
    if (vr) {
        std::fprintf(stderr, "r4fly: VR: built without OpenXR (the xr feature of vcpkg.json)\n");
    }
#endif

    bool running = true;
    double lastView = now();
    int frame = 0;
    double lastStats = now();
    double frameStart = now();
    int framesSinceStats = 0;
    std::vector<uint8_t> pixels;
    while (running && !app.quit) {
        int w;
        int h;
        int ww;
        int wh;
        SDL_GL_GetDrawableSize(app.window, &w, &h);
        SDL_GetWindowSize(app.window, &ww, &wh);
        float pixelScale = (ww > 0 ? (float)w / ww : 1) * uiScale;
        ww = std::max(1, (int)(ww / uiScale));
        wh = std::max(1, (int)(wh / uiScale));
        app.input.wheel = 0;
        app.input.pressed = app.input.released = false;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            bool gui = guiWantsMouse(app) && !app.sceneDrag;
            switch (e.type) {
            case SDL_QUIT:
                running = false;
                break;
            case SDL_KEYDOWN:
                switch (e.key.keysym.sym) {
                case SDLK_F1:
                    app.showGui = !app.showGui;
                    break;
                case SDLK_ESCAPE:
                    running = false;
                    break;
                case SDLK_w:
                    // W moves in WALK and FLY
                    if (app.viewer.mode() == render::Viewer::Mode::INSPECT) {
                        renderer.setWireframe(!renderer.wireframe());
                    }
                    break;
                case SDLK_r:
                    app.playTour(false);
                    app.resetView();
                    break;
                case SDLK_t:
                    app.playTour(!app.touring);
                    break;
                case SDLK_s:
                    if (app.viewer.mode() == render::Viewer::Mode::INSPECT) {
                        app.printStats = !app.printStats;
                    }
                    break;
#ifdef R4FLY_XR
                case SDLK_v:
                    if (headset) {
                        stopVR();
                    } else {
                        startVR();
                    }
                    break;
#endif
                }
                break;
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP: {
                bool down = e.type == SDL_MOUSEBUTTONDOWN;
                app.input.mouseX = e.button.x / uiScale;
                app.input.mouseY = e.button.y / uiScale;
                if (down && !gui && (e.button.button == SDL_BUTTON_LEFT || e.button.button == SDL_BUTTON_RIGHT)) {
                    app.sceneDrag = true;
                }
                if (!app.sceneDrag && (e.button.button == SDL_BUTTON_LEFT || e.button.button == SDL_BUTTON_RIGHT)) {
                    (e.button.button == SDL_BUTTON_LEFT ? app.input.left : app.input.right) = down;
                    (down ? app.input.pressed : app.input.released) = true;
                }
                if (!down && !(SDL_GetMouseState(nullptr, nullptr) & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK))) {
                    app.sceneDrag = false;
                }
                break;
            }
            case SDL_MOUSEMOTION:
                app.input.mouseX = e.motion.x / uiScale;
                app.input.mouseY = e.motion.y / uiScale;
                break;
            case SDL_MOUSEWHEEL:
                if (gui) {
                    app.input.wheel += (float)e.wheel.y;
                }
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_LEAVE) {
                    app.input.mouseX = app.input.mouseY = -1;
                }
                break;
            }
            // the view: the drags, the wheel, the clicks and the keys of the viewer
            app.viewInput.handle(e, app.viewer, gui);
        }
        ui::Rect view = sceneViewport(app, ww, wh);
        int vx = (int)std::lround(view.x * pixelScale);
        int vw = std::max(1, (int)std::lround(view.w * pixelScale));
        {
            const double tv = now();
            const float dt = std::min(0.1f, (float)(tv - lastView) / 1000.0f);
            lastView = tv;
            // the mouse of SDL is in points of the window; the panels in points of the GUI (uiScale)
            app.viewInput.setViewport((int)(view.x * uiScale), (int)(view.y * uiScale), (int)(view.w * uiScale), (int)(view.h * uiScale));
            app.viewInput.keys = app.viewer.mode() != render::Viewer::Mode::INSPECT;
            app.viewInput.update(app.viewer, dt);
            // the tours and the traffic
            updateTours(app, dt);
            app.animationTime += dt;
            for (const auto &[node, an] : app.animated) {
                node->setMatrix(assets::animatorMatrix(an, app.animationTime));
            }
            for (const std::vector<Tour> *list : {&app.tours, &app.traffic}) {
                for (const Tour &t : *list) {
                    t.line->setMask(app.showPaths ? ~0u : 0u);
                }
            }
            app.viewer.apply(app.camera, h > 0 ? (float)vw / h : 1);
            updateZones(app, app.camera.position);
            // a click selects the node under the pointer, in the empty space deselects
            float cx;
            float cy;
            if (app.viewInput.clicked(cx, cy) && view.w > 0 && view.h > 0) {
                scene::Hit hit;
                const scene::Segment ray = app.viewer.rayAt((cx / uiScale - view.x) / view.w, (cy / uiScale - view.y) / view.h);
                if (scene::intersect(*app.models, ray, hit, ~0u, scene::Faces::SHOWN)) {
                    app.selected = hit.node;
                    app.selectedWorld = hit.matrix;
                } else {
                    app.selected = nullptr;
                }
            }
        }
#ifdef R4FLY_AUDIO
        if (soundNode) {
            double ts = now();
            float dt = std::min(0.1f, (float)(ts - lastSound) / 1000.0f);
            lastSound = ts;
            float angle = (float)std::fmod(ts / 8000.0, 1.0) * 2 * 3.14159265f;
            float r = 2 * std::max(soundAround.radius, 0.1f);
            soundNode->setMatrix(translate(soundAround.center + Vec3{r * std::cos(angle), r * std::sin(angle), 0}));
            sound->listener().fromView(app.camera.view);
#ifdef R4FLY_XR
            if (headset && headset->running()) {
                sound->listener().fromCameraPose(headset->head());
            }
#endif
            sound->update(*app.top, dt);
        }
#endif
        if (app.headlight) {
            renderer.environment().lightDirection = normalize(app.viewer.forward() + Vec3{0.3f, 0, -0.6f});
        } else {
            float az = radians(app.lightAzimuth);
            float el = radians(app.lightElevation);
            renderer.environment().lightDirection = -Vec3{std::cos(el) * std::sin(az), std::cos(el) * std::cos(az), std::sin(el)};
        }

        if (app.selected && app.showSelectedBounds && app.showGui && app.showGraph) {
            Sphere s = app.selected->bounds();
            Mat4 parentWorld = app.selectedWorld * inverse(app.selected->matrix());
            float r = std::max(s.radius, 1e-6f);
            app.boundsMarker->setMatrix(parentWorld * translate(s.center) * scale({r, r, r}));
            app.boundsMarker->setMask(~0u);
        } else {
            app.boundsMarker->setMask(0);
        }

#ifdef R4FLY_XR
        if (headset && !headset->pollEvents()) {
            std::printf("r4fly: VR: the session is finished\n");
            stopVR();
        }
        if (headset && headset->running()) {
            double tv = now();
            float dt = std::min(0.1f, (float)(tv - lastMove) / 1000.0f);
            lastMove = tv;
            // the controllers of the last frame on the viewer, then the tracking space under it (a seated space: at the eye)
            vrControls.update(*headset, app.viewer, dt);
            Mat4 origin = app.viewer.trackingOrigin();
            if (!headset->floorLevel()) {
                origin = origin * translate({0, app.viewer.eyeHeight / app.viewer.vrScale, 0});
            }
            headset->setOrigin(origin);
            bool draw = headset->beginFrame();
            for (int i = 0; i < xr::kHands; i++) {
                const xr::Controller &c = headset->controller((xr::Hand)i);
                hands[i]->setMask(c.active ? ~0u : 0u);
                if (c.active) {
                    hands[i]->setMatrix(c.aim);
                }
            }
            aimLine->setMask(vrControls.aiming() ? ~0u : 0u);
            if (vrControls.aiming()) {
                aimLine->setMatrix(segmentMatrix(vrControls.aim().start, vrControls.aim().end));
            }
            if (draw) {
                for (int i = 0; i < headset->eyeCount(); i++) {
                    const xr::Eye &eye = headset->eye(i);
                    renderer.setTarget(eye.target);
                    renderer.render(*app.top, eye.camera, 0, 0, eye.width, eye.height);
                }
                renderer.setTarget({});
            }
            headset->endFrame();
        }
#endif

        guiFrame(app, ww, wh, pixelScale);
        gpu::RenderTargetHandle target = app.post->begin(vw, h);
        renderer.setTarget(target);
        renderer.render(*app.top, app.camera, target ? 0 : vx, 0, vw, h);
        renderer.setTarget({});
        app.post->end(vx, 0, vw, h, w, h);
        if (!app.snapRequest.empty()) {
            pixels.resize((size_t)vw * h * 4);
            if (app.device->readPixels(vx, 0, vw, h, pixels.data()) && savePPM(app.snapRequest.c_str(), vw, h, pixels)) {
                std::printf("r4fly: %s saved\n", app.snapRequest.c_str());
            }
            app.snapRequest.clear();
        }
        app.ui->render();
        app.device->takeStats();

        frame++;
        framesSinceStats++;
        bool last = frames > 0 && frame >= frames;
        if (last && snap) {
            pixels.resize((size_t)w * h * 4);
            if (app.device->readPixels(0, 0, w, h, pixels.data()) && savePPM(snap, w, h, pixels)) {
                std::printf("r4fly: %s saved\n", snap);
            }
        }
        const render::RenderStats &st = renderer.stats();
        double t = now();
        push(app.frameMs, (float)(t - frameStart));
        push(app.cullMs, (float)st.cullMs);
        push(app.drawMs, (float)(st.uploadMs + st.drawMs));
        frameStart = t;
        if (t - lastStats >= 1000 || last) {
            char title[256];
            float fps = (float)(framesSinceStats * 1000.0 / std::max(1.0, t - lastStats));
            std::snprintf(title, sizeof title, "r4fly - %.0f fps, %u draws, %u triangles, %u/%u nodes culled, %u/%u instances culled", fps, st.gpu.drawCalls, st.gpu.triangles, st.nodesCulled, st.nodesVisited, st.instancesCulled, st.instancesVisited);
            SDL_SetWindowTitle(app.window, title);
            if (app.printStats) {
                std::printf("%s\n", title + 8);
            }
            lastStats = t;
            framesSinceStats = 0;
        }
        SDL_GL_SwapWindow(app.window);
        if (last) {
            running = false;
        }
    }
#ifdef R4FLY_XR
    headset.reset();
    for (auto &hand : hands) {
        hand.reset();
    }
    aimLine.reset();
#endif
#ifdef R4FLY_AUDIO
    if (soundNode) {
        app.top->removeChild(soundNode.get());
    }
    soundNode.reset();
    sound.reset();
#endif
    app.ui.reset();
    app.selected = nullptr;
    app.boundsMarker.reset();
    app.tours.clear();
    app.traffic.clear();
    app.animated.clear();
    app.zones.clear();
    app.files.clear();
    app.models.reset();
    app.top.reset();
    app.post.reset();
    app.renderer.reset();
    app.device.reset();
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
    return 0;
}
