// town - a walk in the OpenFlight town of data/openflight. Usage: town [file.flt], ville_with_sky.flt by default.
// The standard viewer (r4/render/viewer.h) in WALK: the eye follows the ground and the walls stop it (ISECT queries of the graph).
// The mouse and the keys: r4/render/viewer_sdl.h (left drag: look, double click: go there, W A S D (Z Q S D on AZERTY): move,
// Shift: run, Space and C: up and down when flying). F walks or flies, V: the next mode (Inspect, Walk, Fly), R back to the start,
// F1 shows or hides the panel, Esc quits.
#include "common/example.h"

#include "r4/assets/model.h"
#include "r4/render/renderer.h"
#include "r4/render/viewer.h"
#include "r4/render/viewer_sdl.h"
#include "r4/scene/node.h"

#include <vector>

namespace {

std::string fmtPosition(r4::Vec3 p) {
    char text[64];
    std::snprintf(text, sizeof text, "x %.0f  y %.0f  z %.1f", p.x, p.y, p.z);
    return text;
}

std::string findTown(int argc, char **argv) {
    if (argc > 1 && argv[1][0] != '-') {
        return argv[1];
    }
    std::string base;
    if (char *b = SDL_GetBasePath()) {
        base = b;
        SDL_free(b);
    }
    const char *tries[] = {"data/openflight/", "samples/openflight/", "../data/openflight/", "../../data/openflight/"};
    for (const std::string &dir : {std::string(), base}) {
        for (const char *t : tries) {
            std::string path = dir + t + "ville_with_sky.flt";
            if (FILE *f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                return path;
            }
        }
    }
    return "data/openflight/ville_with_sky.flt";
}

} // namespace

int main(int argc, char **argv) {
    example::Window win;
    if (!win.open("town", argc, argv)) {
        return 1;
    }
    std::string path = findTown(argc, argv);
    std::string error;
    auto model = r4::assets::loadModel(path, &error);
    if (!model) {
        std::fprintf(stderr, "town: %s\n", error.c_str());
        return 1;
    }
    r4::render::Renderer renderer(*win.device);
    r4::render::Environment &env = renderer.environment();
    env.lightDirection = r4::normalize(r4::Vec3{0.5f, 0.6f, -0.65f});
    env.ambient = {0.35f, 0.37f, 0.42f};
    env.clearColor = {0.55f, 0.7f, 0.9f, 1};
    env.fogColor = {0.75f, 0.82f, 0.92f};
    env.fogStart = 150;
    env.fogEnd = 1500;
    renderer.options().shadows = true;
    auto root = r4::scene::make<r4::scene::Group>();
    root->addChild(renderer.upload(*model));
    std::printf("town: %s\n", path.c_str());

    // the standard viewer: WALK on the ground of the graph (ISECT), FLY, or INSPECT the town
    r4::render::Viewer viewer;
    r4::render::ViewerSDL input;
    viewer.world = root.get();
    viewer.zfar = 6000;
    viewer.setMode(r4::render::Viewer::Mode::WALK);
    viewer.place({0, 0, viewer.eyeHeight + 0.5f}, 0, 0);
    bool showGui = true;
    int mode = 1;
    int preset = 0;

    uint64_t last = SDL_GetPerformanceCounter();
    r4::render::Camera camera;
    while (win.poll([&](const SDL_Event &e) {
        if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            if (e.key.keysym.scancode == SDL_SCANCODE_F) {
                viewer.setMode(viewer.mode() == r4::render::Viewer::Mode::FLY ? r4::render::Viewer::Mode::WALK : r4::render::Viewer::Mode::FLY);
            } else if (e.key.keysym.scancode == SDL_SCANCODE_R) {
                viewer.home();
            } else if (e.key.keysym.sym == SDLK_F1) {
                showGui = !showGui;
            }
        }
        input.handle(e, viewer, showGui && win.gui->wantsMouse());
    })) {
        uint64_t now = SDL_GetPerformanceCounter();
        float dt = std::min((float)(now - last) / (float)SDL_GetPerformanceFrequency(), 0.1f);
        last = now;
        input.setViewport(0, 0, win.pointWidth, win.pointHeight);
        input.update(viewer, dt);
        mode = (int)viewer.mode();

        if (showGui) {
            r4::ui::Context &gui = win.beginGui();
            gui.beginPanel("town", {0, 0, 260, (float)win.pointHeight}, "town");
            gui.message(input.preset == r4::render::ViewerSDL::Preset::MODERN ? "left drag: look, Shift drag: step aside\nwheel: forward, double click: go there\nW A S D: move, Shift: run\nF: walk / fly, V: next mode\nR: back to the start, F1: panel" : "left drag: roam, middle: sidle\nleft + middle: tilt, click: go there\nW A S D: move, Shift: run\nF: walk / fly, V: next mode\nR: back to the start, F1: panel");
            if (gui.radio("Mode", mode, {"Inspect", "Walk", "Fly"})) {
                viewer.setMode((r4::render::Viewer::Mode)mode);
            }
            preset = (int)input.preset;
            if (gui.radio("Mouse", preset, {"Modern", "SGI (3 buttons)"})) {
                input.preset = (r4::render::ViewerSDL::Preset)preset;
            }
            gui.slider("Speed (m/s)", viewer.speed, 1, 50, "%.1f", true);
            gui.slider("Eye Height", viewer.eyeHeight, 0.5f, 5, "%.2f");
            gui.slider("Field of View", viewer.fov, 30, 100, "%.0f");
            gui.columns(2);
            gui.toggle("Shadows", renderer.options().shadows);
            gui.toggle("Fog", env.fog);
            gui.columns(1);
            if (gui.button("Back to the Start")) {
                viewer.home();
            }
            gui.message(fmtPosition(viewer.eye() - r4::Vec3{0, 0, viewer.eyeHeight}).c_str());
            gui.endPanel();
            win.endGui();
        }

        viewer.apply(camera, win.height > 0 ? (float)win.width / win.height : 1);
        renderer.render(*root, camera, 0, 0, win.width, win.height);
        if (showGui) {
            win.drawGui();
        }
        win.swap();
    }
    return 0;
}
