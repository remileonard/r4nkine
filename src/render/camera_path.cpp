// src/render/camera_path.cpp - the paths of perfly: lines joined by arcs (fillets), sampled along their length.
#include "r4/render/camera_path.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace r4::render {

bool CameraPath::load(const std::string &path, std::string *error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) {
            *error = "cannot read " + path;
        }
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    if (!parse(ss.str(), error)) {
        if (error) {
            *error = path + ": " + *error;
        }
        return false;
    }
    return true;
}

bool CameraPath::parse(const std::string &text, std::string *error) {
    std::vector<std::pair<Vec3, Vec3>> lines;
    std::vector<float> fillets; // fillets[i]: between the line i and the next
    bool closed = false;
    std::istringstream in(text);
    std::string line;
    int number = 0;
    auto fail = [&](const std::string &why) {
        if (error) {
            *error = "line " + std::to_string(number) + ": " + why;
        }
        return false;
    };
    while (std::getline(in, line)) {
        number++;
        const size_t hash = line.find('#');
        if (hash != std::string::npos) {
            line.erase(hash);
        }
        std::istringstream words(line);
        std::string command;
        if (!(words >> command)) {
            continue;
        }
        if (command == "speed") {
            float v;
            float a;
            if (!(words >> v >> a) || v < 0 || a < 0) {
                return fail("speed: a speed and an acceleration");
            }
            speed = v;
            acceleration = a;
        } else if (command == "line") {
            Vec3 a;
            Vec3 b;
            if (!(words >> a.x >> a.y >> a.z >> b.x >> b.y >> b.z)) {
                return fail("line: two points");
            }
            lines.push_back({a, b});
            fillets.push_back(0);
        } else if (command == "fillet") {
            float r;
            if (!(words >> r) || r < 0) {
                return fail("fillet: a radius");
            }
            if (lines.empty()) {
                return fail("fillet before a line");
            }
            fillets.back() = r;
        } else if (command == "close") {
            closed = true;
        } else {
            return fail("unknown command " + command);
        }
    }
    if (lines.empty()) {
        return fail("no line");
    }
    closed_ = closed;
    build(lines, fillets);
    return true;
}

void CameraPath::build(const std::vector<std::pair<Vec3, Vec3>> &lines, const std::vector<float> &fillets) {
    const size_t n = lines.size();
    std::vector<Vec3> dir(n);
    std::vector<float> len(n);
    for (size_t i = 0; i < n; i++) {
        const Vec3 d = lines[i].second - lines[i].first;
        len[i] = r4::length(d);
        dir[i] = len[i] > 0 ? d / len[i] : Vec3{0, 1, 0};
    }
    // the corner after the line i: the length cut from the two lines, the turn
    struct Corner {
        float cut = 0;
        float angle = 0;
    };
    std::vector<Corner> corner(n);
    for (size_t i = 0; i < n; i++) {
        const size_t j = (i + 1) % n;
        if ((j == 0 && !closed_) || fillets[i] <= 0 || r4::length(lines[i].second - lines[j].first) > 1e-3f * (1 + len[i])) {
            continue;
        }
        const float angle = std::acos(std::clamp(dot(dir[i], dir[j]), -1.0f, 1.0f));
        if (angle < 1e-4f || angle > kPi - 1e-3f) {
            continue;
        }
        corner[i].angle = angle;
        corner[i].cut = std::min({fillets[i] * std::tan(angle * 0.5f), len[i] * 0.5f, len[j] * 0.5f});
    }
    points_.clear();
    auto push = [this](Vec3 p) {
        if (points_.empty() || r4::length(p - points_.back()) > 1e-4f) {
            points_.push_back(p);
        }
    };
    for (size_t i = 0; i < n; i++) {
        const size_t before = (i + n - 1) % n;
        const float cutStart = (i > 0 || closed_) ? corner[before].cut : 0;
        push(lines[i].first + dir[i] * cutStart);
        const Vec3 end = lines[i].second - dir[i] * corner[i].cut;
        push(end);
        if (corner[i].cut > 0) {
            // the arc tangent to the two lines, in steps of 2 degrees at most
            const size_t j = (i + 1) % n;
            const Vec3 axis = normalize(cross(dir[i], dir[j]));
            const Vec3 inward = normalize(cross(axis, dir[i]));
            const float radius = corner[i].cut / std::tan(corner[i].angle * 0.5f);
            const Vec3 center = end + inward * radius;
            const int steps = std::max(2, (int)std::ceil(degrees(corner[i].angle) / 2));
            for (int k = 1; k < steps; k++) {
                const float a = corner[i].angle * (float)k / (float)steps;
                push(center + Vec3(glm::angleAxis(a, axis) * (end - center)));
            }
        }
    }
    if (closed_ && points_.size() > 1 && r4::length(points_.front() - points_.back()) < 1e-4f) {
        points_.pop_back();
    }
    attrs_.clear();
    measure();
}

void CameraPath::setWaypoints(const std::vector<Waypoint> &points, bool closed) {
    points_.clear();
    attrs_.clear();
    for (const Waypoint &w : points) {
        if (points_.empty() || r4::length(w.position - points_.back()) > 1e-4f) {
            points_.push_back(w.position);
            attrs_.push_back(w);
        }
    }
    closed_ = closed && points_.size() > 2;
    if (closed_ && r4::length(points_.front() - points_.back()) < 1e-4f) {
        points_.pop_back();
        attrs_.pop_back();
    }
    measure();
}

void CameraPath::measure() {
    lengths_.assign(1, 0.0f);
    const size_t segments = closed_ ? points_.size() : points_.size() - 1;
    for (size_t i = 0; i < segments && points_.size() > 1; i++) {
        lengths_.push_back(lengths_.back() + r4::length(points_[(i + 1) % points_.size()] - points_[i]));
    }
}

void CameraPath::locate(float &s, size_t &i, float &f) const {
    const float total = length();
    s = closed_ ? s - total * std::floor(s / total) : std::clamp(s, 0.0f, total);
    const size_t segments = lengths_.size() - 1;
    i = (size_t)(std::upper_bound(lengths_.begin(), lengths_.end(), s) - lengths_.begin());
    i = std::min(i == 0 ? 0 : i - 1, segments - 1);
    const float seg = lengths_[i + 1] - lengths_[i];
    f = seg > 0 ? (s - lengths_[i]) / seg : 0;
}

CameraPath::Sample CameraPath::at(float s) const {
    Sample out;
    sample(s, out.point, out.direction);
    out.speed = speed;
    if (attrs_.empty() || points_.size() < 2 || length() <= 0) {
        if (!attrs_.empty()) {
            out.speed = attrs_[0].speed;
        }
        return out;
    }
    size_t i;
    float f;
    locate(s, i, f);
    const Waypoint &a = attrs_[i % attrs_.size()];
    const Waypoint &b = attrs_[(i + 1) % attrs_.size()];
    out.speed = a.speed + (b.speed - a.speed) * f;
    out.pitch = a.pitch + (b.pitch - a.pitch) * f;
    out.roll = a.roll + (b.roll - a.roll) * f;
    return out;
}

void CameraPath::sample(float s, Vec3 &point, Vec3 &direction) const {
    if (points_.empty()) {
        point = {0, 0, 0};
        direction = {0, 1, 0};
        return;
    }
    const float total = length();
    if (points_.size() < 2 || total <= 0) {
        point = points_[0];
        direction = {0, 1, 0};
        return;
    }
    const size_t segments = lengths_.size() - 1;
    size_t i;
    float f;
    locate(s, i, f);
    const size_t m = points_.size();
    auto at = [&](size_t k) {
        return points_[k % m];
    };
    point = at(i) + (at(i + 1) - at(i)) * f;
    // the direction turns smoothly: the tangents at the two ends of the segment, the mean of the segments about them
    auto segDir = [&](long k) {
        const long count = (long)segments;
        if (!closed_) {
            k = std::clamp(k, 0L, count - 1);
        }
        const size_t a = (size_t)((k % count + count) % count);
        return normalize(at(a + 1) - at(a));
    };
    const Vec3 d = segDir((long)i);
    const Vec3 t0 = normalize(segDir((long)i - 1) + d);
    const Vec3 t1 = normalize(d + segDir((long)i + 1));
    direction = normalize(t0 * (1 - f) + t1 * f);
    if (r4::length(direction) < 0.5f) {
        direction = d;
    }
}

void CameraPath::advance(float &s, float &v, float dt, float scale, float *pause) const {
    if (pause && *pause > 0) {
        *pause -= dt;
        v = 0;
        return;
    }
    const float from = s;
    if (!attrs_.empty()) {
        v = std::max(at(s).speed, 1.0f) * scale;
    } else {
        const float target = speed * scale;
        const float step = acceleration > 0 ? acceleration * dt : 1e30f;
        v = v < target ? std::min(target, v + step) : std::max(target, v - step);
    }
    s += v * dt;
    const float total = length();
    // the first point with a wait between from and s (from in [0, total], s maybe past the end)
    if (pause && !attrs_.empty() && total > 0) {
        const float to = s;
        for (size_t k = 0; k < attrs_.size(); k++) {
            for (float at : {lengths_[k], lengths_[k] + total}) {
                if (attrs_[k].wait > 0 && at > from && at <= to && at <= s) {
                    s = at;
                    *pause = attrs_[k].wait;
                }
            }
        }
    }
    if (closed_ && total > 0) {
        s -= total * std::floor(s / total);
    } else {
        s = std::clamp(s, 0.0f, total);
    }
}

} // namespace r4::render
