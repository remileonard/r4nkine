// r4/render/camera_path.h - a path of the eye, as the paths of perfly (perfly -A town.flt,tour.path,Tour; the pfuPath of libpfutil).
// The text, a command on each line, # for a comment:
//   speed V A                      the speed V (units a second), reached with the acceleration A (units a second squared)
//   line x0 y0 z0 x1 y1 z1         a straight line
//   fillet R                       an arc of radius R between the line before and the line after, tangent to the two
//   close                          the path loops: the end goes back to the start
// The arcs become short lines. sample() gives the point and the direction at a distance along the path; advance() moves along it
// at the speed of the path.
#pragma once

#include "r4/math.h"

#include <string>
#include <vector>

namespace r4::render {

class CameraPath {
public:
    // false, and the reason in error, for a file that cannot be read or a line that is not understood
    bool load(const std::string &path, std::string *error = nullptr);
    bool parse(const std::string &text, std::string *error = nullptr);

    float speed = 10;        // units a second
    float acceleration = 10; // units a second squared

    bool empty() const {
        return points_.size() < 2;
    }
    bool closed() const {
        return closed_;
    }
    float length() const {
        return lengths_.empty() ? 0 : lengths_.back();
    }
    // the polyline of the path, the arcs in short lines (closed: the first point is not repeated)
    const std::vector<Vec3> &points() const {
        return points_;
    }
    // the point and the unit direction at the distance s from the start; closed, s wraps; else it stops at the ends
    void sample(float s, Vec3 &point, Vec3 &direction) const;
    // s and the speed v after dt seconds: v goes to speed * scale with the acceleration, s grows by v (closed, s wraps)
    void advance(float &s, float &v, float dt, float scale = 1) const;

private:
    std::vector<Vec3> points_;
    std::vector<float> lengths_; // from the start to each point (closed: one more, back to the first)
    bool closed_ = false;
    void build(const std::vector<std::pair<Vec3, Vec3>> &lines, const std::vector<float> &fillets);
};

} // namespace r4::render
