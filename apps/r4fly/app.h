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

// a path over a file: a .path of perfly, or a route of the SGI demos in the file (its *PF comments): a tour that the eye flies
// (HOST_RT), or the traffic, a model that travels its route without end
struct Tour {
    std::string name;
    render::CameraPath path; // in the space of the route
    scene::NodePtr place;    // the file in the world
    Mat4 toPlace{1.0f};      // from the space of the route to the file
    std::shared_ptr<scene::Geode> line;
    // the model that travels it (a route), its matrix at rest
    scene::NodePtr vehicle;
    Mat4 vehicleRest{1.0f};
    // the shadow of the model (its group SHADOW, taken out of the model) on the ground under it; toShadow: from the space of the
    // vehicle's children to the parent of the group
    std::shared_ptr<scene::Group> shadow;
    Mat4 toShadow{1.0f};
    bool traffic = false; // not a tour: its model always travels it
    bool start = false;   // HOST_START
    float distance = 0;   // along the path
    float speed = 0;
    float stopped = 0; // seconds at a speed of 0 at the end of an open route
    float pause = 0;   // seconds left on a point with a wait
    // on board: the angles of the eye (heading, pitch, roll) follow those of the route with this delay in seconds (0: at once)
    float smoothTime = 0;
    Vec3 angles{0.0f};
    bool hasAngles = false;
    // the path in the world
    Mat4 toWorld() const {
        return place->matrix() * toPlace;
    }
};

// a view tied to a moving model (the tether views of perfly): the eye at offset in the frame of its path (Y forward, Z up), turned
// by hpr (degrees) from the way it goes
struct TetherView {
    std::string name;
    Vec3 offset{0.0f};
    Vec3 hpr{0.0f};
};

// a config file of perfly (.perfly): the models and options of its "cmdline" lines (-p, -e, -d, -F), the places of its menu
// "Reposition" (loc), its vehicles on paths and its tether views; the positions in the units of the first model
struct PerflyConfig {
    std::string dir; // of the file, with its slash
    std::vector<std::string> models;
    std::vector<std::string> searchPaths;
    bool hasPosition = false;
    Vec3 position{0.0f};
    Vec3 angles{0.0f}; // heading, pitch, roll
    bool drive = false;
    struct Location {
        std::string name;
        Vec3 position;
        Vec3 angles;
    };
    std::vector<Location> locations;
    struct Vehicle {
        std::string name;
        std::string model;
        std::string path;
        Mat4 rest{1.0f}; // from the model to the frame of its path (Y forward, Z up); a vehicle of perfly has X forward
    };
    std::vector<Vehicle> vehicles;
    std::vector<TetherView> tethers;
};
bool loadPerflyConfig(const std::string &path, PerflyConfig &config, std::string *error);

// an aircraft file of the SGI flight demos (.ad): its model (MODELFILE), the places of its moving parts, modeled about their
// joint (SWING the wings, PITCHROLL the elevators, WHEEL the gear: a DOF node and its joint) and its stores (HARDPOINT: a place
// and a model); the frame of the model: X forward, Y right, Z down, in the units of the model
struct AircraftConfig {
    std::string dir; // of the file, with its slash
    std::string model;
    struct Part {
        std::string node;
        Vec3 joint{0.0f};
    };
    std::vector<Part> parts;
    struct Store {
        Vec3 position{0.0f};
        std::string model;
    };
    std::vector<Store> stores;
};
bool loadAircraftConfig(const std::string &path, AircraftConfig &config, std::string *error);
// heading (about Z), pitch (about X), roll (about Y), degrees, as Performer
Mat4 hprMatrix(Vec3 hpr);

// a view saved in a file, in the world
struct SavedView {
    std::string name;
    Vec3 eye;
    float heading = 0;
    float pitch = 0;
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
    // the tours (t plays or stops the selected one) and the traffic
    std::vector<Tour> tours;
    std::vector<Tour> traffic;
    std::vector<SavedView> views;
    int tour = 0;
    bool touring = false;
    float tourScale = 1; // multiplies the speed of the path
    bool showPaths = true;
    bool moveTraffic = true;
    bool chase = true; // a tour with a model: the eye behind it, else on board
    // the eye tied to a model of the traffic (an index in traffic, -1: free), with one of the tether views
    int tether = -1;
    int tetherView = 0;
    std::vector<TetherView> tetherViews;
    void playTour(bool on) {
        touring = on && tour >= 0 && tour < (int)tours.size();
        if (touring) {
            tether = -1;
        }
        if (touring) {
            viewer.setMode(render::Viewer::Mode::FLY);
            tours[tour].speed = 0;
            tours[tour].stopped = 0;
            tours[tour].pause = 0;
            tours[tour].hasAngles = false;
        }
    }
    void showView(const SavedView &v) {
        playTour(false);
        tether = -1;
        viewer.setMode(render::Viewer::Mode::FLY);
        viewer.setEye(v.eye);
        viewer.setAngles(v.heading, v.pitch, 0);
    }
    // a meter of the first file (its units taken as meters) in the world, where each file has a radius of 1: the eye height, the
    // speed and the body of WALK and FLY, and the scale of VR, in true meters
    float meter = 1;

    std::shared_ptr<scene::Group> top;    // the models and the overlay
    std::shared_ptr<scene::Group> models; // what is shown
    std::vector<LoadedFile> files;
    // the transforms that move by themselves (Rotor, Pendulum, Shuttle of Inventor), and their clock in seconds
    std::vector<std::pair<scene::NodePtr, assets::Animator>> animated;
    // the zones of the SGI demos (assets::Zone): a group drawn or not, hit or not, as the eye is in a volume or not
    struct ZoneState {
        scene::NodePtr group;
        assets::Zone zone;
        Mat4 fromWorld{1.0f}; // from the world to the space of the group
        uint32_t mask = ~0u;  // of the group, when it is shown
        uint32_t isectMask = ~0u;
    };
    std::vector<ZoneState> zones;
    double animationTime = 0;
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
