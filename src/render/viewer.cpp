// src/render/viewer.cpp - the standard viewer: INSPECT turns about the target, WALK and FLY about the eye; the seek and the walk use ISECT.
#include "r4/render/viewer.h"

#include <algorithm>
#include <cmath>

namespace r4::render {

namespace {

glm::quat fromHeadingPitch(float heading, float pitch) {
    return glm::angleAxis(radians(heading), axes::kUp) * glm::angleAxis(radians(pitch), axes::kRight);
}

glm::quat lookingAt(Vec3 dir) {
    return fromHeadingPitch(axes::headingOf(dir), std::clamp(axes::pitchOf(dir), -89.0f, 89.0f));
}

// the shortest turn from the unit vector a to the unit vector b
glm::quat turnBetween(Vec3 a, Vec3 b) {
    const Vec3 axis = cross(a, b);
    const float s = length(axis);
    if (s < 1e-6f) {
        return glm::quat(1, 0, 0, 0);
    }
    return glm::angleAxis(std::atan2(s, dot(a, b)), axis / s);
}

Vec3 horizontal(Vec3 v) {
    return v - axes::kUp * axes::heightOf(v);
}

} // namespace

Vec3 Viewer::forward() const {
    return q_ * axes::kForward;
}
Vec3 Viewer::right() const {
    return q_ * axes::kRight;
}
Vec3 Viewer::up() const {
    return q_ * axes::kUp;
}
float Viewer::heading() const {
    return axes::headingOf(forward());
}
float Viewer::pitch() const {
    return axes::pitchOf(forward());
}
float Viewer::roll() const {
    // the up of the view against the up it has without a roll
    const glm::quat level = fromHeadingPitch(heading(), pitch());
    const Vec3 u = up();
    return degrees(std::atan2(dot(u, level * axes::kRight), dot(u, level * axes::kUp)));
}

Sphere Viewer::scene() const {
    if (world && !world->bounds().empty()) {
        return world->bounds();
    }
    return {sceneCenter_, sceneRadius_};
}

void Viewer::setTarget(Vec3 target) {
    eye_ = target - forward() * distance_;
}

void Viewer::setDistance(float distance) {
    const Vec3 t = target();
    distance_ = std::max(distance, 1e-6f);
    eye_ = t - forward() * distance_;
}

void Viewer::setAngles(float heading, float pitch, float roll) {
    const Vec3 t = target();
    q_ = glm::normalize(fromHeadingPitch(heading, std::clamp(pitch, -89.9f, 89.9f)) * glm::angleAxis(radians(roll), axes::kForward));
    if (mode_ == Mode::INSPECT) {
        eye_ = t - forward() * distance_;
    }
}

void Viewer::setHeadingPitch(float heading, float pitch) {
    q_ = fromHeadingPitch(heading, std::clamp(pitch, -89.0f, 89.0f));
}

void Viewer::setMode(Mode m) {
    if (m == mode_) {
        return;
    }
    seekT_ = 1;
    if (m == Mode::INSPECT) {
        // the size of the scene for the near and far planes, and the target: the point looked at, else at the same distance
        scene::Hit hit;
        if (world && scene::intersect(*world, scene::ray(eye_, forward(), 1e5f), hit, isectMask, scene::Faces::SHOWN)) {
            distance_ = std::max(hit.distance, 1e-3f);
        }
    }
    // no roll out of a free trackball
    if (m != Mode::INSPECT || turntable) {
        setHeadingPitch(heading(), pitch());
    }
    const Mode from = mode_;
    mode_ = m;
    if (mode_ == Mode::WALK) {
        if (from == Mode::INSPECT) {
            // the eye of INSPECT is out of the scene: the walk starts at the target, on its ground, looking ahead
            const Vec3 t = target();
            setHeadingPitch(heading(), 0);
            eye_ = t + axes::kUp * eyeHeight;
        }
        stickToGround();
    }
}

void Viewer::frame(const Sphere &s, float heading, float pitch) {
    sceneRadius_ = s.empty() || s.radius <= 0 ? 1 : s.radius;
    const Vec3 center = s.empty() ? Vec3{0, 0, 0} : s.center;
    sceneCenter_ = center;
    distance_ = sceneRadius_ / std::sin(radians(fov) * 0.5f) * 1.05f;
    mode_ = Mode::INSPECT;
    setHeadingPitch(heading, -pitch);
    eye_ = center - forward() * distance_;
    seekT_ = 1;
    homeMode_ = mode_;
    homeEye_ = eye_;
    homeQ_ = q_;
    homeDistance_ = distance_;
}

void Viewer::place(Vec3 eye, float heading, float pitch) {
    eye_ = eye;
    setHeadingPitch(heading, pitch);
    seekT_ = 1;
    if (mode_ == Mode::WALK) {
        stickToGround();
    }
    homeMode_ = mode_;
    homeEye_ = eye_;
    homeQ_ = q_;
    homeDistance_ = distance_;
}

void Viewer::home() {
    mode_ = homeMode_;
    eye_ = homeEye_;
    q_ = homeQ_;
    distance_ = homeDistance_;
    seekT_ = 1;
    if (mode_ == Mode::WALK) {
        stickToGround();
    }
}

void Viewer::rotate(float dx, float dy) {
    if (mode_ == Mode::INSPECT) {
        const Vec3 t = target();
        if (turntable) {
            setHeadingPitch(heading() - dx, pitch() - dy);
        } else {
            q_ = glm::normalize(q_ * glm::angleAxis(radians(-dx), axes::kUp) * glm::angleAxis(radians(-dy), axes::kRight));
        }
        eye_ = t - forward() * distance_;
        return;
    }
    setHeadingPitch(heading() - dx, pitch() - dy);
}

void Viewer::pan(float dx, float dy) {
    if (mode_ == Mode::INSPECT) {
        // the scene follows the pointer
        const float k = 2 * distance_ * std::tan(radians(fov) * 0.5f);
        eye_ += (-right() * dx + up() * dy) * k;
        return;
    }
    // a step to the side, an elevator
    const Vec3 side = normalize(horizontal(right()));
    step((side * dx - axes::kUp * dy) * (speed * 2));
}

void Viewer::dolly(float steps) {
    if (mode_ == Mode::INSPECT) {
        const Vec3 t = target();
        distance_ = std::max(distance_ * std::exp(-0.15f * steps), scene().radius * 1e-4f);
        eye_ = t - forward() * distance_;
        return;
    }
    const Vec3 f = mode_ == Mode::WALK ? normalize(horizontal(forward())) : forward();
    step(f * (steps * speed * 0.25f));
}

void Viewer::move(Vec3 axes, bool run) {
    keys_ = axes;
    run_ = run;
}

bool Viewer::seek(const scene::Segment &ray) {
    scene::Hit hit;
    if (!world || !scene::intersect(*world, ray, hit, isectMask, scene::Faces::SHOWN)) {
        return false;
    }
    seekTo(hit.point);
    return true;
}

void Viewer::seekTo(Vec3 point) {
    const Vec3 to = point - eye_;
    if (length(to) < 1e-5f) {
        return;
    }
    seekEye0_ = eye_;
    seekQ0_ = q_;
    seekD0_ = distance_;
    if (mode_ == Mode::INSPECT) {
        // the point becomes the target, half as far
        const Vec3 f = normalize(to);
        seekD1_ = length(to) * 0.5f;
        seekEye1_ = point - f * seekD1_;
        seekQ1_ = turntable ? lookingAt(f) : glm::normalize(turnBetween(forward(), f) * q_);
    } else if (mode_ == Mode::FLY) {
        seekEye1_ = eye_ + to * 0.5f;
        seekQ1_ = lookingAt(point - seekEye1_);
        seekD1_ = length(point - seekEye1_);
    } else {
        // WALK: half of the way on the ground
        seekEye1_ = eye_ + horizontal(to) * 0.5f;
        float z;
        if (ground(seekEye1_ - axes::kUp * eyeHeight, z)) {
            seekEye1_ += axes::kUp * (z + eyeHeight - axes::heightOf(seekEye1_));
        }
        seekQ1_ = lookingAt(point - seekEye1_);
        seekD1_ = length(point - seekEye1_);
    }
    seekT_ = 0;
}

void Viewer::step(Vec3 delta) {
    if (mode_ != Mode::WALK || !world) {
        eye_ += delta;
        return;
    }
    // each horizontal axis alone, so that the body slides along a wall
    for (const Vec3 &axis : {axes::kRight, axes::kForward}) {
        const float d = dot(delta, axis);
        if (d == 0) {
            continue;
        }
        const Vec3 dir = axis * (d > 0 ? 1.0f : -1.0f);
        const float reach = std::fabs(d) + bodyRadius;
        const Vec3 at = eye_ - axes::kUp * eyeHeight;
        const float knee = wall(at + axes::kUp * stepHeight, dir, reach);
        const float chest = wall(at + axes::kUp * (eyeHeight * 0.8f), dir, reach);
        if (std::min(knee, chest) >= reach) {
            eye_ += axis * d;
        }
    }
    stickToGround();
}

void Viewer::teleport(Vec3 point) {
    seekT_ = 1;
    if (mode_ == Mode::INSPECT) {
        eye_ = point - forward() * distance_;
        return;
    }
    eye_ = point + axes::kUp * eyeHeight;
    if (mode_ == Mode::WALK) {
        stickToGround();
    }
}

void Viewer::turnAbout(Vec3 pivot, float degrees) {
    const glm::quat r = glm::angleAxis(radians(degrees), axes::kUp);
    eye_ = pivot + r * (eye_ - pivot);
    q_ = glm::normalize(r * q_);
}

bool Viewer::ground(Vec3 p, float &z) const {
    scene::Hit hit;
    if (!world || !scene::intersect(*world, {p + axes::kUp * stepHeight, p - axes::kUp * 1e4f}, hit, isectMask)) {
        return false;
    }
    z = axes::heightOf(hit.point);
    return true;
}

float Viewer::wall(Vec3 from, Vec3 dir, float reach) const {
    scene::Hit hit;
    return world && scene::intersect(*world, scene::ray(from, dir, reach), hit, isectMask) ? hit.distance : reach;
}

void Viewer::stickToGround() {
    float z;
    if (ground(eye_ - axes::kUp * eyeHeight, z)) {
        eye_ += axes::kUp * (z + eyeHeight - axes::heightOf(eye_));
    }
}

void Viewer::update(float dt) {
    if (seekT_ < 1) {
        seekT_ = std::min(1.0f, seekT_ + dt / std::max(seekTime, 1e-3f));
        const float s = seekT_ * seekT_ * (3 - 2 * seekT_);
        eye_ = seekEye0_ + (seekEye1_ - seekEye0_) * s;
        q_ = glm::normalize(glm::slerp(seekQ0_, seekQ1_, s));
        distance_ = seekD0_ + (seekD1_ - seekD0_) * s;
        return;
    }
    if (keys_ == Vec3(0)) {
        return;
    }
    const float k = (run_ ? runFactor : 1.0f) * dt;
    if (mode_ == Mode::INSPECT) {
        // the eye and the target together, at a pace of the size of the scene
        eye_ += (right() * keys_.x + forward() * keys_.y + axes::kUp * keys_.z) * (std::max(scene().radius, 1e-3f) * 0.6f * k);
    } else if (mode_ == Mode::FLY) {
        eye_ += (right() * keys_.x + forward() * keys_.y + axes::kUp * keys_.z) * (speed * k);
    } else {
        const Vec3 f = normalize(horizontal(forward()));
        const Vec3 r = normalize(horizontal(right()));
        Vec3 m = r * keys_.x + f * keys_.y;
        if (length(m) > 1) {
            m = normalize(m);
        }
        step(m * (speed * k));
    }
}

void Viewer::apply(Camera &camera, float aspect) {
    aspect_ = aspect > 0 ? aspect : 1;
    if (autoClip) {
        const Sphere s = scene();
        const float r = std::max(s.radius, 1e-3f);
        if (mode_ == Mode::INSPECT) {
            znear = std::max(distance_ - r * 2, distance_ * 0.01f);
            zfar = std::max(distance_ + r * 4, znear * 2);
        } else {
            // the eye in the scene: near enough for the walls in front, far enough for the whole scene
            znear = std::clamp(r * 1e-4f, 1e-3f, 0.1f);
            zfar = std::max(length(eye_ - s.center) + r * 2, znear * 1000);
        }
    }
    camera.lookAt(eye_, eye_ + forward(), up());
    camera.perspective(fov, aspect_, znear, zfar);
}

scene::Segment Viewer::rayAt(float x, float y, float length) const {
    const float t = std::tan(radians(fov) * 0.5f);
    const Vec3 dir = normalize(forward() + right() * ((2 * x - 1) * t * aspect_) + up() * ((1 - 2 * y) * t));
    return scene::ray(eye_, dir, length);
}

Mat4 Viewer::trackingOrigin() const {
    const Vec3 feet = eye_ - axes::kUp * eyeHeight;
    return translate(feet) * glm::rotate(Mat4(1.0f), radians(heading()), axes::kUp) * scale(Vec3(vrScale)) * axes::fromYUpMatrix();
}

} // namespace r4::render
