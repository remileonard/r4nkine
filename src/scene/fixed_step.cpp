// fixed_step.cpp - the fixed time step of the APP phase.
#include "r4/scene/fixed_step.h"

#include <algorithm>

namespace r4::scene {

FixedStep::FixedStep(float step, int maxSteps) : step_(step > 0 ? step : 1 / 120.0f), maxSteps_(std::max(maxSteps, 1)) {
}

int FixedStep::advance(float seconds) {
    accumulator_ += std::max(seconds, 0.0f);
    int steps = 0;
    while (accumulator_ >= step_ && steps < maxSteps_) {
        accumulator_ -= step_;
        steps++;
    }
    // the time late past maxSteps is dropped
    accumulator_ = std::min(accumulator_, step_);
    return steps;
}

} // namespace r4::scene
