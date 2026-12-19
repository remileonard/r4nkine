// r4/scene/fixed_step.h - the fixed time step of the APP phase.
// The time of each frame goes into an accumulator; the simulation then runs whole steps of the same length, as many as the
// accumulator holds. The result does not change with the frame rate. In the loop of the program:
//
//     r4::scene::FixedStep fixedStep(1 / 120.0f);
//     while (window is open) {
//         const int steps = fixedStep.advance(frameSeconds);
//         for (int i = 0; i < steps; i++) {
//             r4::scene::app(*root, appMask); // the callbacks: one step of the simulation each
//         }
//         renderer.render(*root, camera, ...);
//     }
#pragma once

namespace r4::scene {

class FixedStep {
public:
    // step: the length of a step, in seconds; maxSteps: the steps of one frame at most
    explicit FixedStep(float step = 1 / 120.0f, int maxSteps = 8);

    // the steps to run for a frame of these seconds; the time less than a step waits for the next frame. When the steps are
    // more than maxSteps (a slow frame, a pause), the time late is dropped: the simulation goes slower, it does not try to come
    // back and make the next frames slower still.
    int advance(float seconds);

    float step() const {
        return step_;
    }
    // the part of a step that waits in the accumulator, from 0 to 1: to draw a position between the last two steps
    float alpha() const {
        return accumulator_ / step_;
    }
    // no time waiting (after a pause or a new start)
    void reset() {
        accumulator_ = 0;
    }

private:
    float step_;
    int maxSteps_;
    float accumulator_ = 0;
};

} // namespace r4::scene
