// pick - the ISECT queries: a ray from the view selects a cube in a pyramid of 100 cubes. The ray goes from the eye through the
// pointer (or through the cross at the center when the mouse turns the view); a laser from the hand shows it, and a plate on the
// face hit shows the normal. The view: the standard viewer (r4/render/viewer.h, viewer_sdl.h), FLY by default.
// The mouse: a click selects or deselects the cube aimed at, a left drag turns the view, a double click goes there, the wheel goes
// forward. Tab: the mouse turns the view (a game), the cross aims, a click selects; Tab or Esc frees it.
// Keys: W A S D (Z Q S D on AZERTY) move, Space and C go up and down, Shift runs, the arrows turn the view, V: the next view
// (Inspect, Walk, Fly), H: home, E selects, X removes the selected cubes, R builds the pyramid again, G: the ground is hit or not
// (the mask of the query), F1 shows or hides the panel, Esc frees the mouse, else quits.
#include "common/example.h"
#include "common/shapes.h"

#include "r4/render/renderer.h"
#include "r4/render/viewer.h"
#include "r4/render/viewer_sdl.h"
#include "r4/scene/isect.h"
#include "r4/scene/node.h"
#include "r4/ui/ui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <vector>

using namespace r4;

namespace {

// the masks of the queries
constexpr uint32_t kCubes = 1;
constexpr uint32_t kGround = 2;

struct Cube {
    std::shared_ptr<scene::Geode> node;
    std::shared_ptr<render::MaterialInstance> color; // its own color
    std::shared_ptr<render::MaterialInstance> glow;  // selected: lit from inside, and smaller
    Vec3 at;
    bool selected = false;
    bool removed = false;
};

std::shared_ptr<render::MaterialInstance> plain(render::Renderer &renderer, Vec4 color, Vec3 emissive = {0, 0, 0}) {
    assets::Material m;
    m.diffuse = color;
    m.specular = {0.25f, 0.25f, 0.25f};
    m.emissive = emissive;
    return renderer.createMaterial(m);
}

// hue, saturation, value in [0, 1]
Vec4 hsv(float h, float s, float v) {
    auto k = [&](float n) {
        float t = std::fmod(n + h * 6, 6.0f);
        return v - v * s * std::max(0.0f, std::min({t, 4 - t, 1.0f}));
    };
    return {k(5), k(3), k(1), 1};
}

// a matrix whose Y axis is dir (unit) and Z axis is near up
Mat4 alongY(Vec3 dir) {
    Vec3 x = cross(dir, axes::kUp);
    x = length(x) > 1e-4f ? normalize(x) : Vec3{1, 0, 0};
    Vec3 z = cross(x, dir);
    Mat4 m(1.0f);
    m[0] = Vec4(x, 0);
    m[1] = Vec4(dir, 0);
    m[2] = Vec4(z, 0);
    return m;
}

// a matrix whose Z axis is n (unit)
Mat4 alongZ(Vec3 n) {
    Vec3 x = cross(Vec3{0, 1, 0}, n);
    x = length(x) > 1e-4f ? normalize(x) : Vec3{1, 0, 0};
    Vec3 y = cross(n, x);
    Mat4 m(1.0f);
    m[0] = Vec4(x, 0);
    m[1] = Vec4(y, 0);
    m[2] = Vec4(n, 0);
    return m;
}

} // namespace

int main(int argc, char **argv) {
    example::Window win;
    if (!win.open("pick", argc, argv)) {
        return 1;
    }
    render::Renderer renderer(*win.device);
    renderer.environment().clearColor = {0.55f, 0.7f, 0.9f, 1};
    renderer.environment().lightDirection = normalize(Vec3{0.4f, 0.6f, -0.8f});

    auto root = scene::make<scene::Group>();
    root->setName("world");
    auto ground = scene::make<scene::Geode>();
    ground->setName("ground");
    ground->addDrawable(example::drawable(renderer, example::ground(200), {0.35f, 0.45f, 0.3f, 1}));
    ground->setIsectMask(kGround);
    root->addChild(ground);

    // the pyramid: layers of 8 x 5, 7 x 4, 6 x 3, 5 x 2 and 4 x 1 cubes, 100 cubes, one mesh for all
    const std::shared_ptr<render::GpuMesh> cubeMesh = renderer.uploadMesh(example::box({0.96f, 0.96f, 0.96f}));
    // aimed at: white, lit from inside; more when selected too
    auto aimedMaterial = plain(renderer, {1, 1, 1, 1}, {0.45f, 0.45f, 0.45f});
    auto both = plain(renderer, {1, 1, 1, 1}, {0.8f, 0.8f, 0.8f});
    auto pyramid = scene::make<scene::Group>();
    pyramid->setName("pyramid");
    root->addChild(pyramid);
    std::vector<Cube> cubes;
    std::unordered_map<const scene::Node *, int> cubeOf;
    for (int k = 0; k < 5; k++) {
        const int nx = 8 - k;
        const int ny = 5 - k;
        for (int j = 0; j < ny; j++) {
            for (int i = 0; i < nx; i++) {
                Cube c;
                // a rainbow about the pyramid, lighter to the top
                const Vec3 at{i - (nx - 1) * 0.5f, j - (ny - 1) * 0.5f, 0.5f + k};
                const float hue = std::atan2(at.y, at.x) / (2 * kPi) + 0.5f + k * 0.07f;
                const Vec4 color = hsv(hue - std::floor(hue), 0.75f - k * 0.08f, 0.95f);
                c.color = plain(renderer, color);
                c.glow = plain(renderer, color, Vec3(color) * 0.45f);
                c.at = at;
                c.node = scene::make<scene::Geode>();
                char name[32];
                std::snprintf(name, sizeof name, "cube %d.%d.%d", k, i, j);
                c.node->setName(name);
                c.node->setMatrix(translate(at));
                c.node->setIsectMask(kCubes);
                c.node->addDrawable({cubeMesh, c.color});
                cubeOf[c.node.get()] = (int)cubes.size();
                cubes.push_back(c);
                pyramid->addChild(c.node);
            }
        }
    }
    auto look = [&](int index, bool aimed) {
        Cube &c = cubes[index];
        auto mat = aimed && c.selected ? both : aimed ? aimedMaterial : c.selected ? c.glow : c.color;
        if (c.node->drawables()[0].material != mat) {
            c.node->clearDrawables();
            c.node->addDrawable({cubeMesh, mat});
            c.node->setMatrix(translate(c.at) * scale(Vec3(c.selected ? 0.75f : 1.0f)));
        }
    };

    // the laser and the plate on the face hit: shown, but never hit (their ISECT mask is 0)
    auto tools = scene::make<scene::Group>();
    tools->setName("tools");
    tools->setIsectMask(0);
    root->addChild(tools);
    auto laser = scene::make<scene::Geode>();
    laser->addDrawable({renderer.uploadMesh(example::box({0.006f, 1, 0.006f})), plain(renderer, {0.3f, 0, 0, 1}, {1, 0.1f, 0.1f})});
    tools->addChild(laser);
    auto plate = scene::make<scene::Geode>();
    plate->addDrawable({renderer.uploadMesh(example::box({0.3f, 0.3f, 0.02f})), plain(renderer, {0.1f, 0.6f, 0.9f, 1}, {0.1f, 0.5f, 0.8f})});
    tools->addChild(plate);

    // the standard viewer: FLY by default; the seek (double click) and the walk use the ISECT queries of the graph
    render::Viewer viewer;
    render::ViewerSDL input;
    viewer.world = root.get();
    viewer.zfar = 500;
    viewer.speed = 5;
    viewer.setMode(render::Viewer::Mode::FLY);
    viewer.place({0, -14, 4.5f}, 0, -11);
    float rayLength = 100;
    bool hitGround = true;
    bool showGui = true;
    win.escapeQuits = false;
    bool pickNow = false;
    int aimed = -1;
    int removed = 0;
    auto rebuild = [&]() {
        for (size_t i = 0; i < cubes.size(); i++) {
            Cube &c = cubes[i];
            if (c.removed) {
                pyramid->addChild(c.node);
            }
            c.removed = false;
            c.selected = false;
            look((int)i, false);
        }
        removed = 0;
    };
    auto removeSelected = [&]() {
        for (Cube &c : cubes) {
            if (c.selected && !c.removed) {
                pyramid->removeChild(c.node.get());
                c.removed = true;
                c.selected = false;
                removed++;
            }
        }
    };

    render::Camera camera;
    uint64_t last = SDL_GetPerformanceCounter();
    scene::Hit hit;
    bool found = false;
    double queryUs = 0;
    size_t through = 0;
    while (win.poll([&](const SDL_Event &e) {
        const bool overGui = !input.captured() && showGui && win.gui->wantsMouse();
        if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            switch (e.key.keysym.scancode) {
            case SDL_SCANCODE_TAB:
                input.capture(!input.captured());
                return;
            case SDL_SCANCODE_ESCAPE:
                if (input.captured()) {
                    input.capture(false);
                } else {
                    win.quit = true;
                }
                return;
            case SDL_SCANCODE_E:
            case SDL_SCANCODE_RETURN:
                pickNow = true;
                return;
            case SDL_SCANCODE_X:
            case SDL_SCANCODE_DELETE:
                removeSelected();
                return;
            case SDL_SCANCODE_R:
                rebuild();
                return;
            case SDL_SCANCODE_G:
                hitGround = !hitGround;
                return;
            case SDL_SCANCODE_F1:
                showGui = !showGui;
                return;
            default:
                break;
            }
        }
        input.handle(e, viewer, overGui);
    })) {
        uint64_t now = SDL_GetPerformanceCounter();
        float dt = std::min((float)(now - last) / (float)SDL_GetPerformanceFrequency(), 0.1f);
        last = now;

        input.setViewport(0, 0, win.pointWidth, win.pointHeight);
        const uint32_t mask = kCubes | (hitGround ? kGround : 0);
        viewer.isectMask = mask;
        input.update(viewer, dt);
        viewer.apply(camera, win.height > 0 ? (float)win.width / win.height : 1);
        float clickX;
        float clickY;
        if (input.clicked(clickX, clickY)) {
            pickNow = true;
        }
        const Vec3 forward = viewer.forward();
        const Vec3 right = viewer.right();
        const Vec3 eye = viewer.eye();

        // ISECT: the ray from the eye through the pointer, or through the center of the view when the mouse turns the view
        int mx;
        int my;
        SDL_GetMouseState(&mx, &my);
        const bool atPointer = !input.captured() && !(showGui && win.gui->wantsMouse()) && win.pointWidth > 0 && win.pointHeight > 0;
        const scene::Segment ray = atPointer ? viewer.rayAt((float)mx / win.pointWidth, (float)my / win.pointHeight, rayLength) : scene::ray(eye, forward, rayLength);
        auto t0 = std::chrono::steady_clock::now();
        found = scene::intersect(*root, ray, hit, mask);
        auto t1 = std::chrono::steady_clock::now();
        queryUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
        through = scene::intersectAll(*root, ray, mask).size();

        auto it = found ? cubeOf.find(hit.node) : cubeOf.end();
        const int nowAimed = it != cubeOf.end() ? it->second : -1;
        if (pickNow && nowAimed >= 0) {
            cubes[nowAimed].selected = !cubes[nowAimed].selected;
        }
        pickNow = false;
        if (aimed >= 0) {
            look(aimed, false);
        }
        aimed = nowAimed;
        if (aimed >= 0) {
            look(aimed, true);
        }

        // the laser from the hand (right of and below the eye) to the point aimed at, the plate on the face
        const Vec3 up = cross(right, forward);
        const Vec3 hand = eye + right * 0.3f - up * 0.25f + forward * 0.6f;
        const Vec3 end = found ? hit.point : ray.end;
        const float beam = length(end - hand);
        laser->setMatrix(translate(hand) * alongY(normalize(end - hand)) * scale({1, beam, 1}) * translate({0, 0.5f, 0}));
        plate->setMask(found ? 0xffffffffu : 0);
        if (found) {
            plate->setMatrix(translate(hit.point + hit.normal * 0.012f) * alongZ(hit.normal));
        }

        ui::Context &gui = win.beginGui();
        if (showGui) {
            gui.beginPanel("pick", {0, 0, 270, (float)win.pointHeight}, "pick (ISECT)");
            gui.message("The ray goes from the eye through the pointer.\nClick: select. Left drag: turn the view.\nDouble click: go there. Wheel: forward.\n"
                        "Tab: the mouse turns the view (Esc frees it).\nW A S D, Space, C: move. V: next view.\nX: remove the selected cubes.\nR: build again. G: the ground.");
            int selected = 0;
            for (const Cube &c : cubes) {
                selected += c.selected;
            }
            char line[128];
            std::vector<std::pair<std::string, std::string>> rows;
            rows.push_back({"Aimed at", found ? hit.node->name() : "nothing"});
            if (found) {
                std::snprintf(line, sizeof line, "%.2f m", hit.distance);
                rows.push_back({"Distance", line});
                std::snprintf(line, sizeof line, "%.2f %.2f %.2f", hit.point.x, hit.point.y, hit.point.z);
                rows.push_back({"Point", line});
                std::snprintf(line, sizeof line, "%.2f %.2f %.2f", hit.normal.x, hit.normal.y, hit.normal.z);
                rows.push_back({"Normal", line});
                std::snprintf(line, sizeof line, "%u (%s)", hit.triangle, hit.front ? "front" : "back");
                rows.push_back({"Triangle", line});
            }
            std::snprintf(line, sizeof line, "%zu", through);
            rows.push_back({"Hits along the ray", line});
            std::snprintf(line, sizeof line, "%.1f us", queryUs);
            rows.push_back({"Nearest hit query", line});
            std::snprintf(line, sizeof line, "%d", selected);
            rows.push_back({"Selected", line});
            std::snprintf(line, sizeof line, "%d of %zu", (int)cubes.size() - removed, cubes.size());
            rows.push_back({"Cubes", line});
            gui.table(rows);
            gui.slider("Ray Length", rayLength, 2, 300, "%.0f m", true);
            gui.slider("Mouse Look", input.sensitivity, 0.03f, 0.6f, "%.2f deg/pixel", true);
            int mode = (int)viewer.mode();
            if (gui.radio("View", mode, {"Inspect", "Walk", "Fly"})) {
                viewer.setMode((render::Viewer::Mode)mode);
            }
            int preset = (int)input.preset;
            if (gui.radio("Mouse", preset, {"Modern", "SGI (3 buttons)"})) {
                input.preset = (render::ViewerSDL::Preset)preset;
            }
            gui.toggle("Hit the Ground (G)", hitGround);
            gui.columns(2);
            if (gui.button("Remove (X)", selected > 0)) {
                removeSelected();
            }
            if (gui.button("Build Again (R)")) {
                rebuild();
            }
            gui.columns(1);
            if (gui.button("Clear the Selection", selected > 0)) {
                for (size_t i = 0; i < cubes.size(); i++) {
                    cubes[i].selected = false;
                    look((int)i, (int)i == aimed);
                }
            }
            gui.endPanel();
        }
        // the cross at the center of the view when the mouse turns it
        const float cx = win.pointWidth * 0.5f;
        const float cy = win.pointHeight * 0.5f;
        gui.beginCanvas("cross", {0, 0, (float)win.pointWidth, (float)win.pointHeight});
        if (input.captured()) {
            const ui::Color cross = found ? ui::Color::rgb(1, 0.9f, 0.2f) : ui::Color::rgb(1, 1, 1, 0.8f);
            gui.line(cx - 10, cy, cx - 3, cy, cross, 2);
            gui.line(cx + 3, cy, cx + 10, cy, cross, 2);
            gui.line(cx, cy - 10, cx, cy - 3, cross, 2);
            gui.line(cx, cy + 3, cx, cy + 10, cross, 2);
        }
        const char *hint = input.captured() ? "Tab or Esc: free the mouse" : "Tab: turn the view with the mouse (a game)";
        gui.text(cx - gui.textWidth(hint) * 0.5f, win.pointHeight - 28.0f, hint, ui::Color::rgb(1, 1, 1, 0.85f));
        gui.endCanvas();
        win.endGui();

        renderer.render(*root, camera, 0, 0, win.width, win.height);
        win.drawGui();
        win.swap();
    }
    return 0;
}
