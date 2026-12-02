// pick - the ISECT queries: a ray from the view selects a cube in a pyramid of 100 cubes. The ray goes from the eye through the
// cross at the center of the view; a laser from the hand shows it, and a plate on the face hit shows the normal.
// The mouse: a click in the view takes the mouse, which then turns the view (a mouse or a trackpad); then the left button selects
// or deselects the cube aimed at. Tab or Esc frees the mouse for the panel. The right button drags the view too.
// Keys: W A S D (Z Q S D on AZERTY) move, Space and C go up and down, Shift runs, the arrows turn the view, E selects,
// X removes the selected cubes, R builds the pyramid again, G: the ground is hit or not (the mask of the query),
// F1 shows or hides the panel, Esc frees the mouse, else quits.
#include "common/example.h"
#include "common/shapes.h"

#include "r4/render/renderer.h"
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

    Vec3 eye{0, -14, 4.5f};
    float yaw = 0;
    float pitch = -11;
    float rayLength = 100;
    bool hitGround = true;
    bool showGui = true;
    bool looking = false;
    bool captured = false; // the mouse turns the view
    float sensitivity = 0.15f;
    auto capture = [&](bool on) {
        captured = on;
        looking = false;
        SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE);
    };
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
        const bool overGui = !captured && showGui && win.gui->wantsMouse();
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT && !overGui) {
            looking = true;
        } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_RIGHT) {
            looking = false;
        } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT && !overGui) {
            // the first click takes the mouse, the next ones select
            if (captured) {
                pickNow = true;
            } else {
                capture(true);
            }
        } else if (e.type == SDL_MOUSEMOTION && (captured || looking)) {
            yaw -= e.motion.xrel * sensitivity;
            pitch = std::clamp(pitch - e.motion.yrel * sensitivity, -85.0f, 85.0f);
        } else if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            capture(false);
        } else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            switch (e.key.keysym.scancode) {
            case SDL_SCANCODE_TAB:
                capture(!captured);
                break;
            case SDL_SCANCODE_ESCAPE:
                if (captured) {
                    capture(false);
                } else {
                    win.quit = true;
                }
                break;
            case SDL_SCANCODE_E:
            case SDL_SCANCODE_RETURN:
                pickNow = true;
                break;
            case SDL_SCANCODE_X:
            case SDL_SCANCODE_DELETE:
                removeSelected();
                break;
            case SDL_SCANCODE_R:
                rebuild();
                break;
            case SDL_SCANCODE_G:
                hitGround = !hitGround;
                break;
            case SDL_SCANCODE_F1:
                showGui = !showGui;
                break;
            default:
                break;
            }
        }
    })) {
        uint64_t now = SDL_GetPerformanceCounter();
        float dt = std::min((float)(now - last) / (float)SDL_GetPerformanceFrequency(), 0.1f);
        last = now;

        // the camera: a free view
        const Uint8 *keys = SDL_GetKeyboardState(nullptr);
        yaw += ((keys[SDL_SCANCODE_LEFT] ? 1 : 0) - (keys[SDL_SCANCODE_RIGHT] ? 1 : 0)) * 70 * dt;
        pitch = std::clamp(pitch + ((keys[SDL_SCANCODE_UP] ? 1 : 0) - (keys[SDL_SCANCODE_DOWN] ? 1 : 0)) * 50 * dt, -85.0f, 85.0f);
        const float y = radians(yaw);
        const float p = radians(pitch);
        const Vec3 forward{-std::sin(y) * std::cos(p), std::cos(y) * std::cos(p), std::sin(p)};
        const Vec3 ahead{-std::sin(y), std::cos(y), 0};
        const Vec3 right{std::cos(y), std::sin(y), 0};
        Vec3 move{0, 0, 0};
        move += ahead * (float)(keys[SDL_SCANCODE_W] - keys[SDL_SCANCODE_S]);
        move += right * (float)(keys[SDL_SCANCODE_D] - keys[SDL_SCANCODE_A]);
        move += axes::kUp * (float)(keys[SDL_SCANCODE_SPACE] - keys[SDL_SCANCODE_C]);
        const float speed = (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) ? 16.0f : 5.0f;
        if (length(move) > 0) {
            eye += normalize(move) * speed * dt;
        }
        camera.lookAt(eye, eye + forward);
        camera.perspective(60, win.height > 0 ? (float)win.width / win.height : 1, 0.1f, 500);

        // ISECT: the ray from the eye through the center of the view
        const scene::Segment ray = scene::ray(eye, forward, rayLength);
        const uint32_t mask = kCubes | (hitGround ? kGround : 0);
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
            gui.message("The ray goes from the eye through the cross.\nClick in the view: the mouse turns the view,\nthen the left button or E selects.\n"
                        "Tab or Esc: the mouse for the panel.\nW A S D, Space, C: move.\nX: remove the selected cubes.\nR: build again. G: the ground.");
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
            gui.slider("Mouse Look", sensitivity, 0.03f, 0.6f, "%.2f deg/pixel", true);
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
        // the cross at the center of the view
        const float cx = win.pointWidth * 0.5f;
        const float cy = win.pointHeight * 0.5f;
        gui.beginCanvas("cross", {0, 0, (float)win.pointWidth, (float)win.pointHeight});
        const ui::Color cross = found ? ui::Color::rgb(1, 0.9f, 0.2f) : ui::Color::rgb(1, 1, 1, 0.8f);
        gui.line(cx - 10, cy, cx - 3, cy, cross, 2);
        gui.line(cx + 3, cy, cx + 10, cy, cross, 2);
        gui.line(cx, cy - 10, cx, cy - 3, cross, 2);
        gui.line(cx, cy + 3, cx, cy + 10, cross, 2);
        const char *hint = captured ? "Tab or Esc: free the mouse" : "Click in the view to look with the mouse";
        gui.text(cx - gui.textWidth(hint) * 0.5f, win.pointHeight - 28.0f, hint, ui::Color::rgb(1, 1, 1, 0.85f));
        gui.endCanvas();
        win.endGui();

        renderer.render(*root, camera, 0, 0, win.width, win.height);
        win.drawGui();
        win.swap();
    }
    return 0;
}
