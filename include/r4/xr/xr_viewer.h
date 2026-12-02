// r4/xr/xr_viewer.h - the VR controllers on the standard viewer (r4/render/viewer.h). The head is tracked; the viewer places the
// tracking space, and the gestures move it.
//   WALK, FLY: left stick: move where the head looks (the left trigger: faster); right stick to the left or right: a turn by steps
//     about the head (comfort); FLY: right stick up and down: up and down; right trigger held: aim with the ray of the right hand
//     (ISECT of viewer.world), released: teleport there (the head over the point).
//   INSPECT, FLY: the grip of one hand holds the world and moves it; the grips of the two hands move it, turn it about the vertical
//     and scale it (the hands apart: the world grows). This is the INSPECT model of the guidelines: the user holds the scene.
//   Both: B or Y: home; X (the left primary button): the next mode.
// In each frame, after Session::beginFrame:
//   controls.update(session, viewer, dt);
//   viewer.update(dt);                      // or ViewerSDL::update, which calls it
//   session.setOrigin(viewer.trackingOrigin());
#pragma once

#include "r4/render/viewer.h"
#include "r4/xr/xr.h"

namespace r4::xr {

class ViewerControls {
public:
    float snapAngle = 30;  // degrees
    float deadZone = 0.2f; // of the sticks
    bool teleport = true;
    bool grab = true;

    void update(Session &session, render::Viewer &viewer, float dt);

    // the ray of the teleport while the trigger is held, in the world, to draw it; hit: it ends on the point of the teleport
    bool aiming() const {
        return aiming_;
    }
    const scene::Segment &aim() const {
        return aim_;
    }
    bool aimHit() const {
        return aimHit_;
    }

private:
    bool snapArmed_ = true;
    bool aiming_ = false;
    bool aimHit_ = false;
    scene::Segment aim_;
    // the hands in the tracking space at the last frame, while their grip is held
    bool held_[kHands] = {false, false};
    Vec3 last_[kHands];
};

} // namespace r4::xr
