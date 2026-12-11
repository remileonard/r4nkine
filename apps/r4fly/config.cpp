// config.cpp - the config files of perfly (.perfly): its command line, the places of the Reposition menu, the vehicles on their
// paths and the tether views; the aircraft files of the SGI flight demos (.ad).
#include "app.h"

#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace r4fly {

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

} // namespace

Mat4 hprMatrix(Vec3 hpr) {
    return rotate(radians(hpr.x), axes::kUp) * rotate(radians(hpr.y), axes::kRight) * rotate(radians(hpr.z), axes::kForward);
}

bool loadPerflyConfig(const std::string &path, PerflyConfig &config, std::string *error) {
    std::string text;
    if (!readText(path, text, error)) {
        return false;
    }
    config.dir = folderOf(path);
    // a path of the file: from the folder of the config
    auto local = [&](const std::string &p) {
        if (p.empty() || p[0] == '/' || p[0] == '\\' || (p.size() > 1 && p[1] == ':')) {
            return p;
        }
        return config.dir + p;
    };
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
                    config.models.push_back(a);
                    continue;
                }
                const char opt = a[1];
                std::string value = a.substr(2);
                if (value.empty() && withValue.find(opt) != std::string::npos && i + 1 < w.size()) {
                    value = w[++i];
                }
                if (opt == 'p') {
                    config.position = vec3(numbers(value), 0);
                    config.hasPosition = true;
                } else if (opt == 'e') {
                    config.angles = vec3(numbers(value), 0);
                } else if (opt == 'd') {
                    config.drive = true;
                } else if (opt == 'f') {
                    config.drive = false;
                } else if (opt == 'F') {
                    size_t p = 0;
                    while (p <= value.size()) {
                        size_t c = value.find(':', p);
                        if (c == std::string::npos) {
                            c = value.size();
                        }
                        const std::string dir = value.substr(p, c - p);
                        if (!dir.empty()) {
                            config.searchPaths.push_back(dir == "." ? config.dir : local(dir));
                        }
                        p = c + 1;
                    }
                }
            }
        } else if (w[0] == "loc" && w.size() >= 2) {
            const std::vector<float> v = numbersFrom(w, 2);
            config.locations.push_back({w[1], vec3(v, 0), vec3(v, 3)});
        } else if (w[0] == "vehicle" && w.size() >= 4) {
            const std::vector<float> v = numbersFrom(w, 4);
            PerflyConfig::Vehicle veh;
            veh.name = w[1];
            veh.model = w[2];
            veh.path = w[3];
            const float s = v.size() > 6 ? v[6] : 1.0f;
            // the standard orientation of a vehicle of perfly: X forward, Z up; the frame of a path has Y forward
            veh.rest = rotate(radians(90.0f), axes::kUp) * translate(vec3(v, 0)) * hprMatrix(vec3(v, 3)) * scale({s, s, s});
            config.vehicles.push_back(veh);
        } else if (w[0] == "tetherview" && w.size() >= 2) {
            const std::vector<float> v = numbersFrom(w, 2);
            config.tethers.push_back({w[1], vec3(v, 0), vec3(v, 3)});
        }
    }
    if (config.models.empty()) {
        if (error) {
            *error = path + ": no model on its cmdline";
        }
        return false;
    }
    return true;
}

bool loadAircraftConfig(const std::string &path, AircraftConfig &config, std::string *error) {
    std::string text;
    if (!readText(path, text, error)) {
        return false;
    }
    config.dir = folderOf(path);
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        const std::vector<std::string> w = words(line);
        if (w.size() >= 2 && w[0] == "MODELFILE") {
            config.model = w[1];
        } else if (w.size() >= 5 && (w[0] == "SWING" || w[0] == "PITCHROLL" || w[0] == "WHEEL")) {
            // the joint, then the limits and angles of the part (not used: the part at rest)
            config.parts.push_back({w[1], vec3(numbersFrom(w, 2), 0)});
        } else if (w.size() >= 6 && w[0] == "HARDPOINT") {
            // the place, the kind of store (LRMISSILE...), its model
            config.stores.push_back({vec3(numbersFrom({w[1], w[2], w[3]}, 0), 0), w[5]});
        }
    }
    if (config.model.empty()) {
        if (error) {
            *error = path + ": no MODELFILE";
        }
        return false;
    }
    return true;
}

} // namespace r4fly
