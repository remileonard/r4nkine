// app.h - the state of r4fly, shared by its loop (main.cpp) and its GUI (gui.cpp).
#pragma once

#include "r4/assets/model.h"
#include "r4/gpu/device.h"
#include "r4/render/camera_path.h"
#include "r4/render/postprocess.h"
#include "r4/render/renderer.h"
#include "r4/render/viewer.h"
#include "r4/render/viewer_sdl.h"
#include "r4/scene/node.h"
#include "r4/ui/ui.h"

#include <SDL.h>

#include <cmath>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace r4fly {

using namespace r4;

struct LoadedFile {
    std::string path;
    std::shared_ptr<assets::Model> model;
    scene::NodePtr node;
    scene::NodePtr place; // its parent: the file scaled to a radius of 1, beside the others
    size_t triangles = 0;
    size_t lines = 0;
    size_t points = 0;
};

// a path of the eye (.path of perfly) over a file: the tour flies along it
struct Tour {
    std::string name;
    render::CameraPath path; // in the space of the file
    scene::NodePtr place;    // the file in the world
    std::shared_ptr<scene::Geode> line;
};

struct App {
    SDL_Window *window = nullptr;
    std::unique_ptr<gpu::Device> device;
    std::unique_ptr<render::Renderer> renderer;
    std::unique_ptr<render::PostProcess> post; // effects on the frame
    render::Camera camera;
    // the standard viewer: INSPECT the models, WALK or FLY in them; the mouse, the trackpad and the keys
    render::Viewer viewer;
    render::ViewerSDL viewInput;
    float viewH = 30;
    float viewP = 25;
    float viewZ = 1;
    // the tours (t plays or stops the selected one)
    std::vector<Tour> tours;
    int tour = 0;
    bool touring = false;
    float tourDistance = 0;
    float tourSpeed = 0;
    float tourScale = 1; // multiplies the speed of the path
    bool showPaths = true;
    void playTour(bool on) {
        touring = on && tour >= 0 && tour < (int)tours.size();
        if (touring) {
            viewer.setMode(render::Viewer::Mode::FLY);
            tourSpeed = 0;
        }
    }
    // a meter of the first file (its units taken as meters) in the world, where each file has a radius of 1: the eye height, the
    // speed and the body of WALK and FLY, and the scale of VR, in true meters
    float meter = 1;

    std::shared_ptr<scene::Group> top;    // the models and the overlay
    std::shared_ptr<scene::Group> models; // what is shown
    std::vector<LoadedFile> files;
    // the files that could not be read, with the reason, shown in the panel
    std::vector<std::string> errors;

    // the light: over the shoulder of the viewer, or fixed in the world
    bool headlight = true;
    float lightAzimuth = 45;
    float lightElevation = 50;

    std::unique_ptr<ui::Context> ui;
    ui::Input input;        // the mouse of the frame
    bool sceneDrag = false; // a drag that started in the view
    bool quit = false;
    bool showGui = true;
    bool showGraph = true;
    bool showPerf = true;
    // the tree drawn over the view, as the "Show Tree" of perfly
    bool showTree = false;
    bool openTree = false;
    float treePanX = 0; // < 0: fitted to the view
    float treePanY = 0;
    float treeScale = -1;
    float treeDepth = 6; // the levels drawn
    // the open sections of the panel, the open nodes of the tree
    bool openCamera = true;
    bool openLight = false;
    bool openEnv = false;
    bool openRender = false;
    bool openCull = false;
    bool openOptim = false;
    bool openPost = false;
    std::map<scene::Node *, bool> openNodes;
    bool vsync = true;
    bool printStats = false;
    scene::Node *selected = nullptr;
    Mat4 selectedWorld;
    bool showSelectedBounds = true;
    std::map<scene::Node *, uint32_t> hiddenMasks; // the nodes hidden from the graph window
    std::shared_ptr<scene::Geode> boundsMarker;    // the bounding sphere of the selection

    std::deque<float> frameMs;
    std::deque<float> cullMs;
    std::deque<float> drawMs;
    double lastFrameTime = 0;
    std::string snapRequest; // a capture without the GUI at the next frame

    // INSPECT the models from the view of -view, the reach of the shadows about their size
    void resetView() {
        viewer.world = models.get();
        viewer.frame(models->bounds(), viewH, viewP);
        viewer.setDistance(viewer.distance() / (viewZ > 0 ? viewZ : 1));
        viewer.eyeHeight = 1.7f * meter;
        viewer.stepHeight = 0.6f * meter;
        viewer.bodyRadius = 0.4f * meter;
        viewer.speed = 4 * meter;
        viewer.vrScale = meter;
        if (renderer) {
            const float r = viewer.scene().radius;
            renderer->options().shadowDistance = r * 4;
            renderer->options().shadowCasterReach = r * 2;
        }
    }
};

void guiFrame(App &app, int width, int height, float pixelScale); // builds the panels (points)
bool guiWantsMouse(const App &app);
// the part of the window left to the scene, beside the panels (points)
ui::Rect sceneViewport(const App &app, int width, int height);
// the marker of the bounds of the selection, made with the renderer
std::shared_ptr<scene::Geode> makeBoundsMarker(render::Renderer &renderer);

bool savePPM(const char *path, int w, int h, const std::vector<uint8_t> &rgba);

} // namespace r4fly
