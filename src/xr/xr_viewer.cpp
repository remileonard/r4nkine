// src/xr/xr_viewer.cpp - the VR controllers on the standard viewer: the sticks, the turn by steps, the teleport and the grab of the world.
#include "r4/xr/xr_viewer.h"

#include <algorithm>
#include <cmath>

namespace r4::xr {

namespace {

Vec3 horizontal(Vec3 v) {
    return v - axes::kUp * axes::heightOf(v);
}

} // namespace

void ViewerControls::update(Session &session, render::Viewer &viewer, float dt) {
    using Mode = render::Viewer::Mode;
    const Controller &left = session.controller(Hand::LEFT);
    const Controller &right = session.controller(Hand::RIGHT);
    const Mat4 &head = session.head();
    const Vec3 headPos = Vec3(head[3]);

    for (int i = 0; i < kHands; i++) {
        if (session.controller((Hand)i).secondary.pressed) {
            viewer.home();
            session.vibrate((Hand)i, 0.6f, 0.1f);
        }
    }
    if (left.primary.pressed) {
        viewer.setMode(viewer.mode() == Mode::INSPECT ? Mode::WALK : viewer.mode() == Mode::WALK ? Mode::FLY : Mode::INSPECT);
        session.vibrate(Hand::LEFT, 0.4f, 0.05f);
    }

    // the grab of the world: the points under the hands stay under the hands
    const Mat4 toTracking = inverse(session.origin());
    Vec3 now[kHands];
    bool grip[kHands];
    for (int i = 0; i < kHands; i++) {
        const Controller &c = session.controller((Hand)i);
        grip[i] = grab && c.active && c.squeeze > 0.5f && viewer.mode() != Mode::WALK;
        now[i] = transformPoint(toTracking, Vec3(c.grip[3]));
        if (!grip[i] || !held_[i]) {
            last_[i] = now[i];
        }
    }
    const Mat4 before = viewer.trackingOrigin();
    if (grip[0] && grip[1] && held_[0] && held_[1]) {
        // two hands: the scale and the turn of the line between them, then the middle in place
        const Vec3 d0 = last_[1] - last_[0];
        const Vec3 d1 = now[1] - now[0];
        if (length(d1) > 1e-3f && length(d0) > 1e-3f) {
            viewer.vrScale = std::clamp(viewer.vrScale * length(d0) / length(d1), 1e-3f, 1e4f);
        }
        // in the tracking space Y is up: the heading of the line about Y
        const float a0 = std::atan2(d0.x, d0.z);
        const float a1 = std::atan2(d1.x, d1.z);
        float turn = degrees(a1 - a0);
        turn -= 360 * std::floor((turn + 180) / 360);
        viewer.turnAbout(viewer.eye(), -turn);
        const Vec3 was = transformPoint(before, (last_[0] + last_[1]) * 0.5f);
        const Vec3 is = transformPoint(viewer.trackingOrigin(), (now[0] + now[1]) * 0.5f);
        viewer.step(was - is);
    } else {
        for (int i = 0; i < kHands; i++) {
            if (grip[i] && held_[i]) {
                viewer.step(transformPoint(before, last_[i]) - transformPoint(before, now[i]));
                break;
            }
        }
    }
    for (int i = 0; i < kHands; i++) {
        held_[i] = grip[i];
        last_[i] = now[i];
    }

    if (viewer.mode() == Mode::INSPECT) {
        aiming_ = false;
        return;
    }

    // the left stick: where the head looks
    const float speed = viewer.speed * viewer.vrScale * (1 + 4 * left.trigger);
    Vec3 forward = horizontal(-Vec3(head[2]));
    Vec3 side = horizontal(Vec3(head[0]));
    forward = length(forward) > 1e-4f ? normalize(forward) : axes::kForward;
    side = length(side) > 1e-4f ? normalize(side) : axes::kRight;
    Vec2 stick = left.stick;
    if (length(stick) < deadZone) {
        stick = {0, 0};
    }
    Vec3 delta = (side * stick.x + forward * stick.y) * (speed * dt);
    if (viewer.mode() == Mode::FLY && std::abs(right.stick.y) > deadZone) {
        delta += axes::kUp * (right.stick.y * speed * dt);
    }
    if (length(delta) > 0) {
        viewer.step(delta);
    }

    // the right stick: a turn by steps about the head
    if (std::abs(right.stick.x) > 0.7f && snapArmed_) {
        viewer.turnAbout(headPos, right.stick.x > 0 ? -snapAngle : snapAngle);
        snapArmed_ = false;
        session.vibrate(Hand::RIGHT, 0.3f, 0.03f);
    } else if (std::abs(right.stick.x) < 0.3f) {
        snapArmed_ = true;
    }

    // the teleport: aim while the trigger is held, go at its release
    aiming_ = teleport && right.active && right.triggerButton.down;
    if (aiming_ || (teleport && right.triggerButton.released)) {
        const Vec3 from = Vec3(right.aim[3]);
        const Vec3 dir = normalize(-Vec3(right.aim[2]));
        aim_ = scene::ray(from, dir, 200 * viewer.vrScale);
        scene::Hit hit;
        aimHit_ = viewer.world && scene::intersect(*viewer.world, aim_, hit, viewer.isectMask);
        if (aimHit_) {
            aim_.end = hit.point;
        }
        if (right.triggerButton.released && aimHit_) {
            // the head over the point: the rig moves by the offset of the head in it
            const Vec3 feet = viewer.eye() - axes::kUp * viewer.eyeHeight;
            viewer.teleport(hit.point - horizontal(headPos - feet));
            session.vibrate(Hand::RIGHT, 0.5f, 0.06f);
        }
    }
}

} // namespace r4::xr
