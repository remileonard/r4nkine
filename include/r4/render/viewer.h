// r4/render/viewer.h - the standard viewer of R4nkine, after the 3D guidelines of Indigo Magic (SGI, 1996): two models of viewing.
//   INSPECT: the user holds the scene and turns it about a point (a model, an object). The view turns about the target.
//   WALK, FLY: the world is fixed and the user moves in it (a town, a terrain). The view turns about the eye. WALK stays on the
//   ground and the walls stop it (ISECT queries of world); FLY goes everywhere.
// The gestures do not depend on the device: the adapters of the mouse, the trackpad, the keyboard (r4/render/viewer_sdl.h) and of
// the VR controllers (r4/xr/xr_viewer.h) call them. In VR, the viewer places the tracking space (trackingOrigin) and the head moves
// in it.
#pragma once

#include "r4/axes.h"
#include "r4/math.h"
#include "r4/render/renderer.h"
#include "r4/scene/isect.h"

#include <glm/gtc/quaternion.hpp>

namespace r4::render {

class Viewer {
public:
    enum class Mode {
        INSPECT,
        WALK,
        FLY
    };

    // ---- settings
    float fov = 60; // vertical, degrees
    float znear = 0.1f;
    float zfar = 5000;
    // the near and far planes follow the eye and the size of the scene (the bounds of world, else the sphere of frame());
    // apply() writes them in znear and zfar
    bool autoClip = true;
    // INSPECT: the up of the world stays up (a turntable); false: a free trackball
    bool turntable = true;
    // WALK and FLY: in units a second; run multiplies it by runFactor
    float speed = 4;
    float runFactor = 4;
    // WALK: the eye above the feet, the steps that the feet climb, the radius of the body against the walls
    float eyeHeight = 1.7f;
    float stepHeight = 0.6f;
    float bodyRadius = 0.4f;
    // the time of a seek, seconds
    float seekTime = 0.45f;
    // the graph of the ISECT queries (seek, the ground and the walls of WALK) and their mask; null: no seek, WALK flies
    scene::Node *world = nullptr;
    uint32_t isectMask = 0xffffffffu;
    // VR: meters of the tracking space to units of the world (2: the user is twice as large)
    float vrScale = 1;

    Mode mode() const {
        return mode_;
    }
    // keeps the view: INSPECT takes as target the point looked at (ISECT, else at the same distance); from INSPECT, WALK starts on
    // the ground at the target, looking ahead
    void setMode(Mode m);

    // INSPECT this sphere from heading and pitch (of the eye above the target), degrees; it is the home view
    void frame(const Sphere &s, float heading = 30, float pitch = 20);
    // the eye at a point, looking at heading and pitch (degrees, positive above the horizon); WALK puts the feet on the ground
    void place(Vec3 eye, float heading, float pitch);
    // back to the view of frame() or place()
    void home();
    // the eye at a point, the line of sight kept (a path of the eye: render::CameraPath)
    void setEye(Vec3 eye) {
        eye_ = eye;
        seekT_ = 1;
    }
    // INSPECT: the point the view turns about, and its distance; the line of sight is kept
    void setTarget(Vec3 target);
    void setDistance(float distance);
    // degrees: the heading, the pitch of the line of sight, the roll about it (a free trackball); INSPECT keeps the target, WALK
    // and FLY the eye
    void setAngles(float heading, float pitch, float roll = 0);

    // ---- the gestures
    // degrees: dx to the right, dy down (the mouse). INSPECT turns the scene about the target; WALK and FLY turn the head
    void rotate(float dx, float dy);
    // in heights of the view: dx to the right, dy down. INSPECT moves the scene (the target follows); WALK and FLY step to the side
    // and up (an elevator)
    void pan(float dx, float dy);
    // steps (a notch of the wheel is 1), positive closer: INSPECT moves the eye to the target; WALK and FLY go forward
    void dolly(float steps);
    // held keys, -1 to 1: x right, y forward, z up, applied in update(); run: faster
    void move(Vec3 axes, bool run = false);
    // the ray under the pointer: to the point hit (ISECT of world), the half of the way, and the view turns to it. false: no hit
    bool seek(const scene::Segment &ray);
    void seekTo(Vec3 point);
    bool seeking() const {
        return seekT_ < 1;
    }
    // VR and the walk: a move of the eye in the world now (WALK: on the ground, the walls stop it)
    void step(Vec3 delta);
    // the feet (WALK) or the eye to a point, the heading kept: a teleport of VR
    void teleport(Vec3 point);
    // turns about a vertical axis through pivot, degrees (positive to the left): the snap turn of VR about the head
    void turnAbout(Vec3 pivot, float degrees);

    // the seek, the held keys and the ground of WALK
    void update(float dt);
    // the camera of the view; aspect: width / height
    void apply(Camera &camera, float aspect);
    // the ray from the eye through a point of the view, x and y from 0 to 1 from the top left
    scene::Segment rayAt(float x, float y, float length = 1e5f) const;

    // ---- the view
    Vec3 eye() const {
        return eye_;
    }
    Vec3 forward() const;
    Vec3 right() const;
    Vec3 up() const;
    // INSPECT: the point the view turns about
    Vec3 target() const {
        return eye_ + forward() * distance_;
    }
    float distance() const {
        return distance_;
    }
    // degrees: about the up of the world, 0 along axes::kForward, positive to the left; the pitch of the line of sight
    float heading() const;
    float pitch() const;
    float roll() const;
    // the size of the scene: the bounds of world, else the sphere of frame()
    Sphere scene() const;
    // VR: the tracking space (OpenXR: Y up, meters, its floor at the origin) in the world, under the eye, turned to the heading
    Mat4 trackingOrigin() const;

private:
    Mode mode_ = Mode::INSPECT;
    Vec3 eye_{0, -10, 2};
    glm::quat q_{1, 0, 0, 0}; // the view: axes::kForward is the line of sight, axes::kUp its up
    float distance_ = 10;
    float sceneRadius_ = 1;
    Vec3 sceneCenter_{0, 0, 0};
    float aspect_ = 1; // of the last apply()
    Vec3 keys_{0, 0, 0};
    bool run_ = false;
    // the seek: from, to
    float seekT_ = 1;
    Vec3 seekEye0_;
    Vec3 seekEye1_;
    glm::quat seekQ0_;
    glm::quat seekQ1_;
    float seekD0_ = 0;
    float seekD1_ = 0;
    // home
    Mode homeMode_ = Mode::INSPECT;
    Vec3 homeEye_{0, -10, 2};
    glm::quat homeQ_{1, 0, 0, 0};
    float homeDistance_ = 10;

    void setHeadingPitch(float heading, float pitch);
    // WALK: the height of the ground under p, from stepHeight above it; false: none
    bool ground(Vec3 p, float &z) const;
    // the distance along dir (unit) to a wall, up to reach
    float wall(Vec3 from, Vec3 dir, float reach) const;
    void stickToGround();
};

} // namespace r4::render
