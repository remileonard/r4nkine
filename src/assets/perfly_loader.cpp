// perfly_loader.cpp - the text files of the SGI demos around perfly: the config files of perfly (.perfly, a scene), its paths
// (.path) and the aircraft files of the flight demos (.ad, a model).
#include "r4/assets/model.h"

#include "r4/axes.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>

namespace r4::assets {

namespace {

// the words of a line: "quoted strings" are one word; # starts a comment
std::vector<std::string> words(const std::string &line) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < line.size()) {
        const char c = line[i];
        if (c == '#') {
            break;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        std::string w;
        if (c == '"') {
            const size_t end = line.find('"', i + 1);
            w = line.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1);
            i = end == std::string::npos ? line.size() : end + 1;
        } else {
            while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r' && line[i] != '#') {
                w += line[i++];
            }
        }
        out.push_back(w);
    }
    return out;
}

// the numbers of "x,y,z" or "x y z"
std::vector<float> numbers(const std::string &text) {
    std::vector<float> v;
    std::string t = text;
    for (char &c : t) {
        if (c == ',') {
            c = ' ';
        }
    }
    std::istringstream in(t);
    float f;
    while (in >> f) {
        v.push_back(f);
    }
    return v;
}

Vec3 vec3(const std::vector<float> &v, size_t at) {
    return {at < v.size() ? v[at] : 0.0f, at + 1 < v.size() ? v[at + 1] : 0.0f, at + 2 < v.size() ? v[at + 2] : 0.0f};
}

std::vector<float> numbersFrom(const std::vector<std::string> &w, size_t first) {
    std::vector<float> v;
    for (size_t i = first; i < w.size(); i++) {
        for (float f : numbers(w[i])) {
            v.push_back(f);
        }
    }
    return v;
}

bool readText(const std::string &path, std::string &text, std::string *error) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (error) {
            *error = path + ": cannot be read";
        }
        return false;
    }
    char buffer[4096];
    size_t n;
    while ((n = std::fread(buffer, 1, sizeof buffer, f)) > 0) {
        text.append(buffer, n);
    }
    std::fclose(f);
    return true;
}

std::string folderOf(const std::string &path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

std::string nameOf(const std::string &path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool fail(std::string *error, const std::string &why) {
    if (error) {
        *error = why;
    }
    return false;
}

// a point of the polyline, not repeated
void pushPoint(std::vector<Vec3> &points, Vec3 p) {
    if (points.empty() || length(p - points.back()) > 1e-4f) {
        points.push_back(p);
    }
}

// the polyline of the lines, with an arc at each fillet
void buildPath(const std::vector<std::pair<Vec3, Vec3>> &lines, const std::vector<float> &fillets, PerflyPath &path) {
    const size_t n = lines.size();
    std::vector<Vec3> dir(n);
    std::vector<float> len(n);
    for (size_t i = 0; i < n; i++) {
        const Vec3 d = lines[i].second - lines[i].first;
        len[i] = length(d);
        dir[i] = len[i] > 0 ? d / len[i] : Vec3{0, 1, 0};
    }
    // the corner after the line i: the length cut from the two lines, the turn
    std::vector<float> cut(n, 0.0f);
    std::vector<float> turn(n, 0.0f);
    for (size_t i = 0; i < n; i++) {
        const size_t j = (i + 1) % n;
        if ((j == 0 && !path.closed) || fillets[i] <= 0 || length(lines[i].second - lines[j].first) > 1e-3f * (1 + len[i])) {
            continue;
        }
        const float angle = std::acos(std::clamp(dot(dir[i], dir[j]), -1.0f, 1.0f));
        if (angle < 1e-4f || angle > kPi - 1e-3f) {
            continue;
        }
        turn[i] = angle;
        cut[i] = std::min({fillets[i] * std::tan(angle * 0.5f), len[i] * 0.5f, len[j] * 0.5f});
    }
    path.points.clear();
    for (size_t i = 0; i < n; i++) {
        const size_t before = (i + n - 1) % n;
        const float cutStart = (i > 0 || path.closed) ? cut[before] : 0;
        pushPoint(path.points, lines[i].first + dir[i] * cutStart);
        const Vec3 end = lines[i].second - dir[i] * cut[i];
        pushPoint(path.points, end);
        if (cut[i] > 0) {
            // the arc tangent to the two lines, in steps of 2 degrees at most
            const size_t j = (i + 1) % n;
            const Vec3 axis = normalize(cross(dir[i], dir[j]));
            const Vec3 inward = normalize(cross(axis, dir[i]));
            const float radius = cut[i] / std::tan(turn[i] * 0.5f);
            const Vec3 center = end + inward * radius;
            const int steps = std::max(2, (int)std::ceil(degrees(turn[i]) / 2));
            for (int k = 1; k < steps; k++) {
                const float a = turn[i] * (float)k / (float)steps;
                pushPoint(path.points, center + Vec3(glm::angleAxis(a, axis) * (end - center)));
            }
        }
    }
    if (path.closed && path.points.size() > 1 && length(path.points.front() - path.points.back()) < 1e-4f) {
        path.points.pop_back();
    }
}

// a vehicle of a config of perfly
struct Vehicle {
    std::string name;
    std::string model;
    std::string path;
    Mat4 rest{1.0f}; // from the model to the frame of its path (Y forward, Z up); a vehicle of perfly has X forward
};

// the vehicle on its path under the root of the scene: a group of the route, a group of the vehicle at rest in it, its model
void addVehicle(Model &scene, const std::string &dir, const Vehicle &v) {
    std::string error;
    const std::string modelFile = findAsset(dir, v.model);
    std::shared_ptr<Model> model = modelFile.empty() ? nullptr : loadModel(modelFile, &error);
    PerflyPath path;
    const std::string pathFile = findAsset(dir, v.path);
    if (!model || pathFile.empty() || !loadPerflyPath(pathFile, path, &error) || path.points.size() < 2) {
        std::fprintf(stderr, "r4: perfly: vehicle %s: %s\n", v.name.c_str(), error.empty() ? "its model or its path is not found" : error.c_str());
        return;
    }
    const int route = (int)scene.nodes.size();
    Node routeNode;
    routeNode.name = v.name;
    scene.nodes.push_back(routeNode);
    scene.nodes[0].children.push_back(route);
    const int vehicle = (int)scene.nodes.size();
    Node vehicleNode;
    vehicleNode.name = v.name + " model";
    vehicleNode.local = v.rest;
    scene.nodes.push_back(vehicleNode);
    scene.nodes[route].children.push_back(vehicle);
    appendModel(scene, *model, vehicle, Mat4(1.0f));
    Route r;
    r.name = v.name;
    r.node = route;
    r.vehicle = vehicle;
    r.closed = path.closed;
    r.pathSpeed = true;
    r.acceleration = path.acceleration;
    for (const Vec3 &p : path.points) {
        RoutePoint rp;
        rp.position = p;
        rp.speed = path.speed;
        r.points.push_back(rp);
    }
    scene.routes.push_back(r);
}

} // namespace

bool parsePerflyPath(const std::string &text, PerflyPath &path, std::string *error) {
    std::vector<std::pair<Vec3, Vec3>> lines;
    std::vector<float> fillets; // fillets[i]: between the line i and the next
    PerflyPath out;
    std::istringstream in(text);
    std::string line;
    int number = 0;
    while (std::getline(in, line)) {
        number++;
        const std::string at = "line " + std::to_string(number) + ": ";
        const size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line.erase(hash);
        }
        std::istringstream w(line);
        std::string command;
        if (!(w >> command)) {
            continue;
        }
        if (command == "speed") {
            if (!(w >> out.speed >> out.acceleration) || out.acceleration < 0) {
                return fail(error, at + "speed: a speed and an acceleration");
            }
        } else if (command == "line") {
            Vec3 a;
            Vec3 b;
            if (!(w >> a.x >> a.y >> a.z >> b.x >> b.y >> b.z)) {
                return fail(error, at + "line: two points");
            }
            lines.push_back({a, b});
            fillets.push_back(0);
        } else if (command == "fillet") {
            float r;
            if (!(w >> r) || r < 0) {
                return fail(error, at + "fillet: a radius");
            }
            if (lines.empty()) {
                return fail(error, at + "fillet before a line");
            }
            fillets.back() = r;
        } else if (command == "close") {
            out.closed = true;
        } else {
            return fail(error, at + "unknown command " + command);
        }
    }
    if (lines.empty()) {
        return fail(error, "line " + std::to_string(number) + ": no line");
    }
    buildPath(lines, fillets, out);
    path = out;
    return true;
}

bool loadPerflyPath(const std::string &file, PerflyPath &path, std::string *error) {
    std::string text;
    if (!readText(file, text, error)) {
        return false;
    }
    if (!parsePerflyPath(text, path, error)) {
        if (error) {
            *error = file + ": " + *error;
        }
        return false;
    }
    return true;
}

std::shared_ptr<Model> loadAircraft(const std::string &path, std::string *error) {
    std::string text;
    if (!readText(path, text, error)) {
        return nullptr;
    }
    const std::string dir = folderOf(path);
    std::string modelName;
    struct Part {
        std::string node;
        Vec3 joint;
    };
    std::vector<Part> parts;
    struct Store {
        Vec3 position;
        std::string model;
    };
    std::vector<Store> stores;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        const std::vector<std::string> w = words(line);
        if (w.size() >= 2 && w[0] == "MODELFILE") {
            modelName = w[1];
        } else if (w.size() >= 5 && (w[0] == "SWING" || w[0] == "PITCHROLL" || w[0] == "WHEEL")) {
            // the joint, then the limits and angles of the part (not used: the part at rest)
            parts.push_back({w[1], vec3(numbersFrom(w, 2), 0)});
        } else if (w.size() >= 6 && w[0] == "HARDPOINT") {
            // the place, the kind of store (LRMISSILE...), its model
            stores.push_back({vec3(numbersFrom({w[1], w[2], w[3]}, 0), 0), w[5]});
        }
    }
    if (modelName.empty()) {
        fail(error, path + ": no MODELFILE");
        return nullptr;
    }
    const std::string modelFile = findAsset(dir, modelName);
    if (modelFile.empty()) {
        fail(error, path + ": " + modelName + " not found");
        return nullptr;
    }
    std::shared_ptr<Model> model = loadModel(modelFile, error);
    if (!model || model->nodes.empty()) {
        return nullptr;
    }
    model->source = path;
    // the moving parts are modeled about their joint (a DOF node): at rest at their joint
    for (const Part &part : parts) {
        bool found = false;
        for (Node &n : model->nodes) {
            if (n.name == part.node) {
                n.local = translate(part.joint) * n.local;
                found = true;
            }
        }
        if (!found) {
            std::fprintf(stderr, "r4: ad: %s: no node %s\n", nameOf(path).c_str(), part.node.c_str());
        }
    }
    // the frame of the aircraft: X forward, Y right, Z down; Z up
    model->nodes[0].local = rotate(radians(180.0f), axes::kRight) * model->nodes[0].local;
    // the stores in the frame of the aircraft, under its root
    std::map<std::string, std::shared_ptr<Model>> storeModels;
    for (const Store &store : stores) {
        auto it = storeModels.find(store.model);
        if (it == storeModels.end()) {
            const std::string file = findAsset(dir, store.model);
            std::string why;
            std::shared_ptr<Model> m = file.empty() ? nullptr : loadModel(file, &why);
            if (!m) {
                std::fprintf(stderr, "r4: ad: %s: the store %s %s\n", nameOf(path).c_str(), store.model.c_str(), file.empty() ? "not found" : why.c_str());
            }
            it = storeModels.emplace(store.model, m).first;
        }
        if (it->second) {
            const int n = appendModel(*model, *it->second, 0, translate(store.position));
            model->nodes[n].name = store.model;
        }
    }
    return model;
}

std::shared_ptr<Model> loadPerfly(const std::string &path, std::string *error) {
    std::string text;
    if (!readText(path, text, error)) {
        return nullptr;
    }
    const std::string dir = folderOf(path);
    std::vector<std::string> models;
    bool hasPosition = false;
    Vec3 position{0.0f};
    Vec3 angles{0.0f};
    bool drive = false;
    std::vector<View> places;
    std::vector<Vehicle> vehicles;
    std::vector<Tether> tethers;
    std::istringstream lines(text);
    std::string line;
    // the options of perfly that take a value (in the same word or the next one)
    const std::string withValue = "AabcCEeFgHiIjJkKlmMnoOpPqQrRsStTwWXyYz";
    while (std::getline(lines, line)) {
        const std::vector<std::string> w = words(line);
        if (w.empty()) {
            continue;
        }
        if (w[0] == "cmdline") {
            for (size_t i = 1; i < w.size(); i++) {
                const std::string &a = w[i];
                if (a.size() < 2 || a[0] != '-') {
                    models.push_back(a);
                    continue;
                }
                const char opt = a[1];
                std::string value = a.substr(2);
                if (value.empty() && withValue.find(opt) != std::string::npos && i + 1 < w.size()) {
                    value = w[++i];
                }
                if (opt == 'p') {
                    position = vec3(numbers(value), 0);
                    hasPosition = true;
                } else if (opt == 'e') {
                    angles = vec3(numbers(value), 0);
                } else if (opt == 'd') {
                    drive = true;
                } else if (opt == 'f') {
                    drive = false;
                } else if (opt == 'F') {
                    // the search paths, from the folder of the config (. is that folder)
                    size_t p = 0;
                    while (p <= value.size()) {
                        size_t c = value.find(':', p);
                        if (c == std::string::npos) {
                            c = value.size();
                        }
                        const std::string folder = value.substr(p, c - p);
                        if (folder == ".") {
                            addSearchPath(dir);
                        } else if (!folder.empty()) {
                            const bool absolute = folder[0] == '/' || folder[0] == '\\' || (folder.size() > 1 && folder[1] == ':');
                            addSearchPath(absolute ? folder : dir + folder);
                        }
                        p = c + 1;
                    }
                }
            }
        } else if (w[0] == "loc" && w.size() >= 2) {
            const std::vector<float> v = numbersFrom(w, 2);
            View view;
            view.name = w[1];
            view.eye = vec3(v, 0);
            view.heading = v.size() > 3 ? v[3] : 0.0f;
            view.pitch = v.size() > 4 ? v[4] : 0.0f;
            places.push_back(view);
        } else if (w[0] == "vehicle" && w.size() >= 4) {
            const std::vector<float> v = numbersFrom(w, 4);
            Vehicle veh;
            veh.name = w[1];
            veh.model = w[2];
            veh.path = w[3];
            const float s = v.size() > 6 ? v[6] : 1.0f;
            // the standard orientation of a vehicle of perfly: X forward, Z up; the frame of a path has Y forward
            veh.rest = rotate(radians(90.0f), axes::kUp) * translate(vec3(v, 0)) * axes::hprMatrix(vec3(v, 3)) * scale({s, s, s});
            vehicles.push_back(veh);
        } else if (w[0] == "tetherview" && w.size() >= 2) {
            const std::vector<float> v = numbersFrom(w, 2);
            tethers.push_back({w[1], vec3(v, 0), vec3(v, 3)});
        }
    }
    if (models.empty()) {
        fail(error, path + ": no model on its cmdline");
        return nullptr;
    }
    // the scene: the models at the root, as perfly loads them; the positions are in their units
    auto scene = std::make_shared<Model>();
    scene->source = path;
    Node root;
    root.name = nameOf(path);
    scene->nodes.push_back(root);
    int loaded = 0;
    std::string why;
    for (const std::string &m : models) {
        const std::string file = findAsset(dir, m);
        std::shared_ptr<Model> model = file.empty() ? nullptr : loadModel(file, &why);
        if (!model) {
            std::fprintf(stderr, "r4: perfly: %s: %s\n", m.c_str(), file.empty() ? "not found" : why.c_str());
            continue;
        }
        const int n = appendModel(*scene, *model, 0, Mat4(1.0f));
        scene->nodes[n].name = m;
        loaded++;
    }
    if (loaded == 0) {
        fail(error, path + ": no model could be loaded");
        return nullptr;
    }
    for (const View &v : places) {
        scene->views.push_back(v);
    }
    if (hasPosition) {
        View start;
        start.name = "Start";
        start.eye = position;
        start.heading = angles.x;
        start.pitch = angles.y;
        start.start = true;
        start.walk = drive;
        scene->views.push_back(start);
    }
    for (const Vehicle &v : vehicles) {
        addVehicle(*scene, dir, v);
    }
    for (const Tether &t : tethers) {
        scene->tethers.push_back(t);
    }
    return scene;
}

} // namespace r4::assets
