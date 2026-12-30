// load.cpp - the scene of r4fly from its files: the models side by side, their tours, their traffic, their zones and their views.
#include "app.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace r4fly {

namespace {

bool isPathFile(const std::string &f) {
    return f.size() > 5 && f.compare(f.size() - 5, 5, ".path") == 0;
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

// all that belongs to the files; the settings of the user stay
void clearScene(App &app) {
    // the nodes are named by their address there
    app.selected = nullptr;
    app.openNodes.clear();
    app.hiddenMasks.clear();
    app.viewer.world = nullptr;
    app.tours.clear();
    app.traffic.clear();
    app.views.clear();
    app.tetherViews.clear();
    app.tour = 0;
    app.touring = false;
    app.tether = -1;
    app.tetherView = 0;
    app.hasStart = false;
    app.animated.clear();
    app.animationTime = 0;
    app.zones.clear();
    app.treePanX = 0;
    app.treePanY = 0;
    app.treeScale = -1;
    app.models->removeAllChildren();
    app.files.clear();
}

} // namespace

std::string baseName(const std::string &path) {
    const size_t s = path.find_last_of("/\\");
    return s == std::string::npos ? path : path.substr(s + 1);
}

bool loadFiles(App &app, const std::vector<std::string> &files, const std::vector<float> &units) {
    render::Renderer &renderer = *app.renderer;
    std::string error;
    std::vector<std::shared_ptr<assets::Model>> loaded(files.size());
    std::vector<std::string> errors;
    bool anyModel = false;
    bool anyPath = false;
    for (size_t i = 0; i < files.size(); i++) {
        if (isPathFile(files[i])) {
            anyPath = true;
            continue;
        }
        loaded[i] = assets::loadModel(files[i], &error);
        if (loaded[i]) {
            anyModel = true;
        } else {
            std::fprintf(stderr, "r4fly: %s\n", error.c_str());
            errors.push_back(baseName(files[i]) + ": " + error);
        }
    }
    if (anyModel) {
        clearScene(app);
    }
    app.errors = errors;
    if (!anyModel && !anyPath) {
        return false;
    }

    float x = 0;
    // a .path goes over the file before it, or over the first one
    std::vector<std::pair<std::string, int>> pathFiles;
    for (size_t fi = 0; fi < files.size(); fi++) {
        const std::string &f = files[fi];
        if (isPathFile(f)) {
            pathFiles.push_back({f, (int)app.files.size() - 1});
            continue;
        }
        const std::shared_ptr<assets::Model> &model = loaded[fi];
        if (!model) {
            continue;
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
        if (app.state >= 0) {
            node->setStateFilter((uint32_t)app.state);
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
            // in meters, at their true size: the first file where it is, the others side by side on its right
            const float u = units[fi];
            const float r = s.radius * u;
            const Vec3 at = app.files.empty() ? s.center * u : Vec3(x + r, 0, 0);
            place->setMatrix(translate(at) * scale({u, u, u}) * translate(-s.center));
            x = at.x + 1.2f * r;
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
            if (r.pathSpeed) {
                // a vehicle of a config of perfly: the speed of its path, reached with its acceleration
                std::vector<Vec3> points;
                for (const assets::RoutePoint &p : r.points) {
                    points.push_back(p.position);
                }
                t.path.setPoints(points, r.closed);
                t.path.speed = r.points[0].speed;
                t.path.acceleration = r.acceleration;
            } else {
                std::vector<render::CameraPath::Waypoint> wp;
                for (const assets::RoutePoint &p : r.points) {
                    wp.push_back({p.position, p.speed, p.pitch, p.roll, p.wait});
                }
                t.path.setWaypoints(wp, r.closed);
            }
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
            if (v.start && !app.hasStart) {
                app.hasStart = true;
                app.start = sv;
                app.startWalk = v.walk;
            }
        }
        // the tether views of a config of perfly
        if (!model->tethers.empty()) {
            app.tetherViews = model->tethers;
        }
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
    return anyModel;
}

} // namespace r4fly
