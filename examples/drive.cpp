// drive - a car on a circuit: the APP phase (the input, a small physics engine at a fixed step), ISECT (the wheels and the walls
// ask the graph where the ground is) and the rendering (a chase or a cockpit camera). The loop of main:
//   - the events of the frame (win.poll, then win.events);
//   - APP: the controls, then fixedStep.advance(dt) steps, each one r4::scene::app(root): the callback of each car (CarStep)
//     runs one step of its physics, the callback of the group of the cars (CarContacts) pushes apart the cars that touch;
//   - the camera, the instruments and the panel;
//   - CULL and DRAW: renderer.render.
// Usage: drive [-shadows] [-car car.flt] [circuit.flt or .cflt]. -shadows: the shadows of the sun (also in the panel). With the circuit of Macau of the SGI demos (Macau/macau.cflt), the car is
// Macau/models/car2.flt, and the back faces of Macau are drawn. Without a file: the town of data/openflight (ville_with_sky.flt),
// the cars on its ring road (ville_with_sky.path) with voiture.flt; without the town, a ring of walls made in code and a box car.
// -car: the model of all the cars; its wheels (the node roues) and its bounds give the shape of the physics.
// The car: a rigid body on 4 wheels. Each wheel casts a ray down (its suspension: a spring and a damper), its tire pushes along
// and across the ground (grip in a circle, the slip angle across), the rear wheels drive, the four brake; the air drags and
// pushes down. Segments around the body find the walls: the car is pushed out and bounces. The decor that a car goes through
// (OpenFlight *PF NO_COLL) has not the ISECT bit assets::ISECT_SOLID, so the queries skip it.
// Keys: arrows or W A S D (Z Q S D on AZERTY): throttle, brake (and reverse), steer; a game controller: the left stick, the
// triggers. M: the auto pilot (it follows the route of the circuit) or the driver; a drive key takes over. C: chase or cockpit,
// R: back on the route, F1: the panel, Esc quits.
#include "common/example.h"
#include "common/shapes.h"

#include "r4/assets/model.h"
#include "r4/render/camera_path.h"
#include "r4/render/renderer.h"
#include "r4/render/viewer.h"
#include "r4/scene/fixed_step.h"
#include "r4/scene/isect.h"
#include "r4/scene/node.h"

#include <chrono>
#include <string>
#include <vector>

namespace {

using r4::Mat4;
using r4::Vec3;
using r4::Vec4;
using Mat3 = glm::mat3;

constexpr float kGravity = 9.81f;
constexpr float kAir = 1.2f;        // kg / m3
constexpr float kStep = 1 / 120.0f; // the step of the physics, seconds

// what the driver (or the auto pilot) asks, -1 to 1
struct Controls {
    float throttle = 0;
    float brake = 0; // stopped: reverse
    float steer = 0; // positive to the left
};

struct Settings {
    float mass = 550;           // kg, with the driver
    float power = 150;          // kW
    float maxDrive = 6500;      // N, the drive at a low speed
    float grip = 1.6f;          // the friction of the tires
    float peakSlip = 0.12f;     // radians: the slip angle of the full grip across
    float spring = 35000;       // N/m, each wheel
    float damper = 2200;        // N s/m, each wheel
    float travel = 0.10f;       // m, the suspension at rest above the static sag
    float dragArea = 0.9f;      // m2, Cd x area
    float downforceArea = 2.0f; // m2, Cl x area
    float maxSteer = 0.35f;     // radians, at a low speed
    // the drive of a rear wheel that slides across (past the peak slip) goes down, to half of it
    bool tractionControl = true;
};

struct Wheel {
    Vec3 center; // at rest, from the center of mass, in the car
    float radius = 0.21f;
    bool front = false;
    float compression = 0; // m, of the last step
    float spin = 0;        // radians, for the drawing
    bool contact = false;
};

// the shape of a car for the physics, in its model (on the ground at z 0, the nose to +Y). The default: the F3 of Macau (car2).
struct CarShape {
    Vec3 wheels[4] = {{-0.58f, 0.98f, 0.25f}, {0.58f, 0.98f, 0.25f}, {-0.67f, -0.97f, 0.25f}, {0.67f, -0.97f, 0.25f}}; // the centers: FL FR RL RR
    float wheelRadius = 0.21f;
    float centerOfMass = 0.3f;   // its height
    Vec3 size{1.6f, 3.1f, 0.6f}; // the box of the inertia
    float front = 1.7f;          // the body, for the walls and the other cars: its nose, its tail, its half width
    float rear = 1.45f;
    float halfWidth = 0.85f;
};

struct Car {
    Vec3 position{0.0f}; // the center of mass
    Mat3 rotation{1.0f}; // columns: right, forward, up
    Vec3 velocity{0.0f};
    Vec3 spin{0.0f};               // the angular velocity, radians a second
    float steer = 0;               // radians, of the front wheels
    float drift = 0;               // radians: the angle of the velocity to the right of the nose (the slip of the body)
    Vec3 centerOfMass{0, 0, 0.3f}; // in the model (its origin on the ground)
    Mat3 inverseInertia{1.0f};     // in the car
    Wheel wheels[4];
    CarShape shape;
    int queries = 0;  // ISECT queries of the last step
    int contacts = 0; // walls touched in the last step

    Vec3 right() const {
        return rotation[0];
    }
    Vec3 forward() const {
        return rotation[1];
    }
    Vec3 up() const {
        return rotation[2];
    }
    Mat4 matrix() const {
        Mat4 m(rotation);
        m[3] = Vec4(position, 1);
        return m * r4::translate(-centerOfMass);
    }
    // the speed along the car, m/s
    float speed() const {
        return glm::dot(velocity, forward());
    }
};

// a box of this size and mass: its inertia, inverted
Mat3 inverseBoxInertia(float mass, Vec3 size) {
    const Vec3 s2 = size * size;
    return Mat3(Vec3(12 / (mass * (s2.y + s2.z)), 0, 0), Vec3(0, 12 / (mass * (s2.x + s2.z)), 0), Vec3(0, 0, 12 / (mass * (s2.x + s2.y))));
}

// the wheels and the body of the shape of the car
void setupCar(Car &car, const Settings &set) {
    const CarShape &sh = car.shape;
    car.centerOfMass = {0, 0, sh.centerOfMass};
    car.inverseInertia = inverseBoxInertia(set.mass, sh.size);
    for (int i = 0; i < 4; i++) {
        car.wheels[i].center = sh.wheels[i] - car.centerOfMass;
        car.wheels[i].radius = sh.wheelRadius;
        car.wheels[i].front = i < 2;
    }
}

// the shape of a car model: its wheels in the node "roues" (the four in one: a group of vertices in each corner), its body in
// its bounds; the default shape when the model has no such node
CarShape shapeOf(const r4::assets::Model &model) {
    CarShape sh;
    Vec3 lo(1e30f), hi(-1e30f);
    Vec3 wlo[4], whi[4];
    for (int i = 0; i < 4; i++) {
        wlo[i] = Vec3(1e30f);
        whi[i] = Vec3(-1e30f);
    }
    bool wheels = false;
    // the nodes with their matrices in the model: the root first, each child after its parent
    std::vector<std::pair<int, Mat4>> stack = {{0, Mat4(1.0f)}};
    while (!stack.empty()) {
        const int n = stack.back().first;
        const Mat4 m = stack.back().second * model.nodes[n].local;
        stack.pop_back();
        const bool isWheel = model.nodes[n].name == "roues";
        for (int mi : model.nodes[n].meshes) {
            for (const r4::assets::Vertex &v : model.meshes[mi].vertices) {
                const Vec3 p = r4::transformPoint(m, v.position);
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
                if (isWheel) {
                    const int k = (p.y > 0 ? 0 : 2) + (p.x > 0 ? 1 : 0);
                    wlo[k] = glm::min(wlo[k], p);
                    whi[k] = glm::max(whi[k], p);
                    wheels = true;
                }
            }
        }
        for (int c : model.nodes[n].children) {
            stack.push_back({c, m});
        }
    }
    if (!wheels || lo.x > hi.x) {
        return sh;
    }
    for (int i = 0; i < 4; i++) {
        sh.wheels[i] = (wlo[i] + whi[i]) * 0.5f;
    }
    sh.wheelRadius = (whi[0].z - wlo[0].z) * 0.5f;
    sh.size = hi - lo;
    sh.centerOfMass = std::max(sh.wheels[0].z + 0.05f, 0.35f * hi.z);
    sh.front = hi.y;
    sh.rear = -lo.y;
    sh.halfWidth = std::max(hi.x, -lo.x);
    return sh;
}

// the car on the point, turned to the direction, on the ground under it (an ISECT ray down)
void placeCar(Car &car, r4::scene::Node &world, Vec3 point, Vec3 direction) {
    Vec3 f = direction - Vec3(0, 0, direction.z);
    f = glm::length(f) > 1e-6f ? r4::normalize(f) : Vec3(0, 1, 0);
    float ground = point.z;
    r4::scene::Hit hit;
    if (r4::scene::intersect(world, {point + Vec3(0, 0, 20), point - Vec3(0, 0, 200)}, hit, r4::assets::ISECT_SOLID)) {
        ground = hit.point.z;
    }
    car.rotation = Mat3(glm::cross(f, Vec3(0, 0, 1)), f, Vec3(0, 0, 1));
    car.position = Vec3(point.x, point.y, ground + car.centerOfMass.z + 0.05f);
    car.velocity = car.spin = Vec3(0.0f);
    car.steer = 0;
    for (Wheel &w : car.wheels) {
        w.compression = 0;
    }
}

// one step of the physics: the forces of the wheels (ISECT rays), of the air and of the weight; the move; the walls (ISECT
// segments around the body)
void stepCar(Car &car, r4::scene::Node &world, const Controls &in, const Settings &set, float h) {
    const Vec3 up = car.up();
    const Vec3 fwd = car.forward();
    const Vec3 right = car.right();
    const float along = car.speed();
    car.queries = 0;

    // the drift: the velocity to the right of the nose (0 when slow)
    const float speed2d = std::hypot(glm::dot(car.velocity, fwd), glm::dot(car.velocity, right));
    car.drift = speed2d > 2 ? std::atan2(glm::dot(car.velocity, right), along) : 0;

    // the steering goes to its target at 3 radians a second. At a speed less of it (a help on the straights); but a counter steer
    // (against the drift) goes up to the drift and 3 degrees: it puts the front wheels back along the way the car goes
    const float help = set.maxSteer / (1 + std::fabs(along) / 25);
    const bool counter = in.steer * car.drift < 0;
    const float limit = counter ? std::min(set.maxSteer, std::max(help, std::fabs(car.drift) + 0.05f)) : help;
    const float target = in.steer * limit;
    car.steer += std::clamp(target - car.steer, -3 * h, 3 * h);

    // the drive of the rear wheels: the power, or the grip at a low speed; down when stopped: reverse
    float drive = in.throttle * std::min(set.maxDrive, set.power * 1000 / std::max(std::fabs(along), 1.0f));
    float brake = in.brake;
    if (in.brake > 0 && along < 0.5f && in.throttle <= 0) {
        drive = along > -8 ? -in.brake * 2500 : 0;
        brake = 0;
    }

    Vec3 force(0, 0, -set.mass * kGravity);
    Vec3 torque(0.0f);
    const float staticSag = set.mass * kGravity / 4 / set.spring;
    for (Wheel &w : car.wheels) {
        // the ray of the suspension: from the top of its travel down through the bottom of the tire; at rest (the spring pressed
        // by the static sag) the wheel is where the model draws it
        const float reach = set.travel + w.radius + staticSag;
        const Vec3 start = car.position + car.rotation * (w.center + Vec3(0, 0, set.travel));
        r4::scene::Hit hit;
        car.queries++;
        w.contact = r4::scene::intersect(world, {start, start - up * reach}, hit, r4::assets::ISECT_SOLID);
        if (!w.contact) {
            w.compression = 0;
            continue;
        }
        const float x = reach - hit.distance;
        const float rate = (x - w.compression) / h;
        w.compression = x;
        const float load = std::max(0.0f, set.spring * x + set.damper * rate);
        Vec3 n = hit.normal;
        if (glm::dot(n, up) < 0) {
            n = -n;
        }
        // the tire: along its heading on the ground, and across
        const float s = w.front ? car.steer : 0;
        const Vec3 heading = fwd * std::cos(s) - right * std::sin(s);
        Vec3 along_ = heading - n * glm::dot(heading, n);
        along_ = glm::length(along_) > 1e-6f ? r4::normalize(along_) : fwd;
        const Vec3 across = glm::cross(along_, n);
        const Vec3 arm = hit.point - car.position;
        const Vec3 vc = car.velocity + glm::cross(car.spin, arm);
        const float vl = glm::dot(vc, along_);
        const float vs = glm::dot(vc, across);
        const float slip = std::atan2(vs, std::max(std::fabs(vl), 1.5f));
        float lateral = -set.grip * load * std::clamp(slip / set.peakSlip, -1.0f, 1.0f);
        float longitudinal = -vl * 15; // the rolling
        if (!w.front) {
            // the traction control: less drive as the tire slides across past its peak
            const float over = std::clamp((std::fabs(slip) - set.peakSlip) / set.peakSlip, 0.0f, 1.0f);
            longitudinal += drive / 2 * (set.tractionControl ? 1 - 0.5f * over : 1.0f);
        }
        longitudinal -= brake * set.grip * set.mass * kGravity / 4 * std::clamp(vl / 0.5f, -1.0f, 1.0f);
        // the circle of the grip
        const float limit = set.grip * load;
        const float total = std::hypot(longitudinal, lateral);
        if (total > limit && total > 0) {
            longitudinal *= limit / total;
            lateral *= limit / total;
        }
        const Vec3 f = up * load + along_ * longitudinal + across * lateral;
        force += f;
        torque += glm::cross(arm, f);
        w.spin += vl / w.radius * h;
    }

    // the air: the drag against the velocity, the wings down
    const float speed = glm::length(car.velocity);
    force -= car.velocity * (0.5f * kAir * set.dragArea * speed);
    force -= up * (0.5f * kAir * set.downforceArea * along * along);

    // the move: velocities first (semi-implicit Euler), then the position and the rotation
    const Mat3 invI = car.rotation * car.inverseInertia * glm::transpose(car.rotation);
    car.velocity += force / set.mass * h;
    car.spin += invI * torque * h;
    car.spin *= 1 - 0.5f * h;
    car.position += car.velocity * h;
    const float angle = glm::length(car.spin) * h;
    if (angle > 1e-9f) {
        car.rotation = Mat3(r4::rotate(angle, car.spin / glm::length(car.spin))) * car.rotation;
    }
    const Vec3 f = r4::normalize(car.rotation[1]);
    const Vec3 u = r4::normalize(car.rotation[2] - f * glm::dot(car.rotation[2], f));
    car.rotation = Mat3(glm::cross(f, u), f, u);

    // the walls: segments from inside the body to its edge, 0.2 m above the ground
    car.contacts = 0;
    const float z = 0.2f - car.centerOfMass.z;
    const float nose = car.shape.front, tail = car.shape.rear, hw = car.shape.halfWidth;
    const Vec3 edges[8] = {{0, nose, z}, {-0.88f * hw, 0.82f * nose, z}, {0.88f * hw, 0.82f * nose, z}, {-hw, 0, z}, {hw, 0, z}, {-0.94f * hw, -0.9f * tail, z}, {0.94f * hw, -0.9f * tail, z}, {0, -tail, z}};
    for (const Vec3 &e : edges) {
        const Vec3 inner = car.position + car.rotation * Vec3(0, e.y * 0.3f, z);
        const Vec3 outer = car.position + car.rotation * e;
        r4::scene::Hit hit;
        car.queries++;
        if (!r4::scene::intersect(world, {inner, outer}, hit, r4::assets::ISECT_SOLID)) {
            continue;
        }
        Vec3 n = hit.normal - car.up() * glm::dot(hit.normal, car.up());
        if (glm::length(n) < 0.3f) {
            continue; // the ground or a slope, not a wall
        }
        n = r4::normalize(n);
        if (glm::dot(n, outer - inner) > 0) {
            n = -n;
        }
        car.contacts++;
        car.position += n * (glm::length(outer - inner) - hit.distance);
        // the bounce: an impulse at the point, 0.3 of the speed into the wall comes back; the wall rubs
        const Vec3 arm = hit.point - car.position;
        const Mat3 invIw = car.rotation * car.inverseInertia * glm::transpose(car.rotation);
        const Vec3 vp = car.velocity + glm::cross(car.spin, arm);
        const float vn = glm::dot(vp, n);
        if (vn >= 0) {
            continue;
        }
        const float k = 1 / set.mass + glm::dot(n, glm::cross(invIw * glm::cross(arm, n), arm));
        const float j = -1.3f * vn / k;
        car.velocity += n * (j / set.mass);
        car.spin += invIw * glm::cross(arm, n * j);
        const Vec3 vt = vp - n * vn;
        if (glm::length(vt) > 1e-3f) {
            car.velocity -= r4::normalize(vt) * std::min(0.3f * j / set.mass, glm::length(vt) * 0.5f);
        }
    }
}

// the auto pilot: it looks ahead on the route (pure pursuit) and drives at the speed that the turns ahead allow
struct Pilot {
    r4::render::CameraPath path;
    float s = 0;        // the point of the route nearest to the car (it grows lap after lap)
    float lane = 0;     // meters to the right of the route
    float limit = 1e9f; // m/s: the speed of the car just ahead

    void track(Vec3 p) {
        float best = 1e30f;
        float found = s;
        for (float d = -10; d <= 40; d += 0.5f) {
            const Vec3 q = path.at(s + d).point;
            const float dist = glm::length(Vec2d(q - p));
            if (dist < best) {
                best = dist;
                found = s + d;
            }
        }
        s = found;
    }
    static Vec3 Vec2d(Vec3 v) {
        return {v.x, v.y, 0};
    }
    // the turn of the route at a point: the angle between the chords of 8 m before and after it, over 8 m (a sharp corner of
    // the route counts in full)
    float curvature(float at) const {
        const Vec3 p = path.at(at).point;
        const Vec3 a = Vec2d(p - path.at(at - 8).point);
        const Vec3 b = Vec2d(path.at(at + 8).point - p);
        if (glm::length(a) < 1e-3f || glm::length(b) < 1e-3f) {
            return 0;
        }
        return std::acos(std::clamp(glm::dot(r4::normalize(a), r4::normalize(b)), -1.0f, 1.0f)) / 8;
    }
    Controls drive(const Car &car, const Settings &set) {
        track(car.position);
        const float v = std::max(car.speed(), 0.0f);
        const float ahead = 4 + 0.25f * v; // short: a street circuit has walls
        const r4::render::CameraPath::Sample at = path.at(s + ahead);
        const Vec3 d = at.point + glm::cross(Vec2d(at.direction), Vec3(0, 0, 1)) * lane - car.position;
        const float x = glm::dot(d, car.right());
        const float wheelbase = car.shape.wheels[0].y - car.shape.wheels[2].y;
        const float angle = std::atan2(2 * wheelbase * x, ahead * ahead);
        Controls c;
        c.steer = std::clamp(-angle / set.maxSteer * (1 + v / 25), -1.0f, 1.0f);
        // the speed: what the turns ahead allow (1 g across), braking at 1 g to them; the speed of the route
        const float lateral = 1.0f * kGravity;
        float want = std::max(path.at(s + ahead).speed, 15.0f);
        for (float k = 0; k <= 150; k += 5) {
            const float c2 = std::max(curvature(s + k), 1e-4f);
            want = std::min(want, std::sqrt(lateral / c2 + 2 * lateral * k));
        }
        want = std::min(want, limit);
        const float e = want - v;
        c.throttle = std::clamp(e * 0.4f, 0.0f, 1.0f);
        c.brake = v > 1 ? std::clamp(-e * 0.3f, 0.0f, 1.0f) : 0.0f; // stopped, the brake would reverse
        return c;
    }
};

// a point of the middle line of a stadium (two straights and two half circles), t from 0 to 1 along it, and its direction
Vec3 stadiumPoint(float t, float straight, float radius, Vec3 &dir) {
    const float len = 2 * straight + 2 * r4::kPi * radius;
    float d = t * len;
    if (d < straight) {
        dir = {1, 0, 0};
        return Vec3(-straight / 2 + d, -radius, 0);
    }
    d -= straight;
    if (d < r4::kPi * radius) {
        const float a = -r4::kPi / 2 + d / radius;
        dir = {-std::sin(a), std::cos(a), 0};
        return Vec3(straight / 2 + radius * std::cos(a), radius * std::sin(a), 0);
    }
    d -= r4::kPi * radius;
    if (d < straight) {
        dir = {-1, 0, 0};
        return Vec3(straight / 2 - d, radius, 0);
    }
    d -= straight;
    const float a = r4::kPi / 2 + d / radius;
    dir = {-std::sin(a), std::cos(a), 0};
    return Vec3(-straight / 2 + radius * std::cos(a), radius * std::sin(a), 0);
}

// the ring of the circuit made in code: a ground, two walls of red and white blocks, a route along the middle
void makeRing(r4::render::Renderer &renderer, r4::scene::Group &world, Pilot &pilot) {
    auto ground = r4::scene::make<r4::scene::Geode>();
    ground->addDrawable(example::drawable(renderer, example::ground(900), {0.35f, 0.5f, 0.3f, 1}));
    world.addChild(ground);
    const float straight = 160;
    const float radius = 70;
    const int blocks = 160;
    const auto red = example::drawable(renderer, example::box({4.1f, 0.6f, 1}), {0.8f, 0.15f, 0.1f, 1});
    const auto white = example::drawable(renderer, example::box({4.1f, 0.6f, 1}), {0.9f, 0.9f, 0.9f, 1});
    std::vector<r4::render::CameraPath::Waypoint> points;
    for (int i = 0; i < blocks; i++) {
        Vec3 dir;
        const Vec3 c = stadiumPoint((i + 0.5f) / blocks, straight, radius, dir);
        const Vec3 side = glm::cross(dir, Vec3(0, 0, 1));
        for (float w : {-8.0f, 8.0f}) {
            auto block = r4::scene::make<r4::scene::Geode>();
            block->addDrawable(i % 2 ? red : white);
            Mat4 m(1.0f);
            m[0] = Vec4(dir, 0);
            m[1] = Vec4(-side, 0);
            m[3] = Vec4(c + side * w + Vec3(0, 0, 0.5f), 1);
            block->setMatrix(m);
            world.addChild(block);
        }
        points.push_back({c, 45});
    }
    pilot.path.setWaypoints(points, true);
}

// a box car with four wheels, when there is no model: the body, and the front and rear wheels, each pair a group to spin
r4::scene::NodePtr makeBoxCar(r4::render::Renderer &renderer, Vec4 color, r4::scene::NodePtr &frontWheels, r4::scene::NodePtr &rearWheels) {
    auto car = r4::scene::make<r4::scene::Group>();
    auto body = r4::scene::make<r4::scene::Geode>();
    body->addDrawable(example::drawable(renderer, example::box({1.2f, 3.0f, 0.45f}), color));
    body->setMatrix(r4::translate({0, 0.1f, 0.35f}));
    car->addChild(body);
    const auto tire = example::drawable(renderer, example::cylinder(0.21f, 0.21f, -0.12f, 0.12f), {0.1f, 0.1f, 0.1f, 1});
    for (int axle = 0; axle < 2; axle++) {
        auto pair = r4::scene::make<r4::scene::Group>();
        for (float x : {-0.62f, 0.62f}) {
            auto t = r4::scene::make<r4::scene::Geode>();
            t->addDrawable(tire);
            t->setMatrix(r4::translate({x, axle ? -0.97f : 0.98f, 0.25f}) * r4::rotate(r4::kPi / 2, {0, 1, 0}));
            pair->addChild(t);
        }
        car->addChild(pair);
        (axle ? rearWheels : frontWheels) = pair;
    }
    return car;
}

// a pair of wheels turned about its axle
void spinWheels(const r4::scene::NodePtr &pair, const Mat4 &rest, float y, float angle) {
    if (pair) {
        pair->setMatrix(r4::translate({0, y, 0.25f}) * r4::rotate(-angle, {1, 0, 0}) * r4::translate({0, -y, -0.25f}) * rest);
    }
}

// a car of the race: its body, its pilot, its settings, its nodes
struct Racer {
    Car body;
    Pilot pilot;
    Settings settings;
    std::shared_ptr<r4::scene::Group> place; // its matrix: the body
    r4::scene::NodePtr frontWheels;
    r4::scene::NodePtr rearWheels;
    Mat4 frontRest{1.0f};
    Mat4 rearRest{1.0f};
    float stuck = 0;
    float upsideDown = 0;

    void reset(r4::scene::Node &world) {
        const r4::render::CameraPath::Sample a = pilot.path.at(pilot.s);
        const Vec3 side = glm::cross(Pilot::Vec2d(a.direction), Vec3(0, 0, 1));
        placeCar(body, world, a.point + (glm::length(side) > 0 ? r4::normalize(side) : side) * pilot.lane, a.direction);
    }
    // the graph follows the body
    void pose() {
        place->setMatrix(body.matrix());
        spinWheels(frontWheels, frontRest, 0.98f, body.wheels[0].spin);
        spinWheels(rearWheels, rearRest, -0.97f, body.wheels[2].spin);
    }
};

// two cars that touch: each is two circles (its front and its rear) of its half width on the ground; they are pushed apart and
// bounce
void collideCars(Car &a, Car &b, float massA, float massB) {
    const float ra = a.shape.halfWidth, rb = b.shape.halfWidth;
    const float fa = std::max(a.shape.front - ra, 0.1f), fb = std::max(b.shape.front - rb, 0.1f);
    const float ta = std::max(a.shape.rear - ra, 0.1f), tb = std::max(b.shape.rear - rb, 0.1f);
    for (float ya : {fa, -ta}) {
        for (float yb : {fb, -tb}) {
            const Vec3 ca = a.position + a.forward() * ya;
            const Vec3 cb = b.position + b.forward() * yb;
            Vec3 d = cb - ca;
            d.z = 0;
            const float dist = glm::length(d);
            if (dist >= ra + rb || dist < 1e-4f) {
                continue;
            }
            const Vec3 n = d / dist;
            const float push = (ra + rb - dist) / (massA + massB);
            a.position -= n * (push * massB);
            b.position += n * (push * massA);
            const float vn = glm::dot(b.velocity - a.velocity, n);
            if (vn < 0) {
                const float j = -1.3f * vn / (1 / massA + 1 / massB);
                a.velocity -= n * (j / massA);
                b.velocity += n * (j / massB);
            }
        }
    }
}

// the race: the cars, the world they drive on and the controls of the driver. The APP phase runs its steps: each car has an APP
// callback (CarStep) that runs one step of its physics, and the group of the cars one (CarContacts) that pushes apart the cars
// that touch, once all of them moved.
struct Race {
    std::vector<Racer> racers; // the player first
    r4::scene::Node *world = nullptr;
    Controls driver;       // the keys or the game controller, read once a frame
    bool autoPilot = true; // the player too follows the route
    size_t count = 0;      // the cars in the race: all, or the player alone
    int queries = 0;       // the ISECT queries of the frame

    // one step of the car i: its pilot (or the driver), its physics (ISECT inside), then its nodes follow it
    void stepRacer(size_t i) {
        Racer &rc = racers[i];
        // a pilot slows down behind a car in its way: closer than 25 m ahead, in its lane
        rc.pilot.limit = 1e9f;
        for (size_t j = 0; j < count; j++) {
            const Vec3 d = racers[j].body.position - rc.body.position;
            const float ahead = glm::dot(d, rc.body.forward());
            if (j != i && ahead > 2 && ahead < 25 && std::fabs(glm::dot(d, rc.body.right())) < 1.8f) {
                rc.pilot.limit = std::min(rc.pilot.limit, std::max(racers[j].body.speed(), 0.0f) + (ahead - 8) * 0.5f);
            }
        }
        const Controls c = piloted(i) ? rc.pilot.drive(rc.body, rc.settings) : driver;
        stepCar(rc.body, *world, c, rc.settings, kStep);
        queries += rc.body.queries;
        rc.pose();
    }

    // the contacts of the cars in the race, once each of them made its step
    void collide() {
        for (size_t i = 0; i < count; i++) {
            for (size_t j = i + 1; j < count; j++) {
                collideCars(racers[i].body, racers[j].body, racers[i].settings.mass, racers[j].settings.mass);
            }
        }
    }

    bool piloted(size_t i) const {
        return i > 0 || autoPilot;
    }

    // the cars in the race are drawn and run their APP callbacks; the others are neither drawn nor moved
    void setCount(size_t n) {
        count = n;
        for (size_t i = 0; i < racers.size(); i++) {
            racers[i].place->setMask(i < count ? 0xffffffffu : 0);
            racers[i].place->setAppMask(i < count ? 0xffffffffu : 0);
        }
    }

    // once a frame: a car upside down for 2 s, fallen, or a pilot against a wall for 2 s goes back on the route (a little ahead)
    void checkCars(float dt) {
        for (size_t i = 0; i < count; i++) {
            Racer &rc = racers[i];
            rc.upsideDown = rc.body.up().z < 0.3f ? rc.upsideDown + dt : 0;
            rc.stuck = piloted(i) && std::fabs(rc.body.speed()) < 0.5f ? rc.stuck + dt : 0;
            if (rc.upsideDown > 2 || rc.stuck > 2 || rc.body.position.z < rc.pilot.path.at(rc.pilot.s).point.z - 100) {
                rc.pilot.track(rc.body.position);
                rc.pilot.s += rc.stuck > 2 ? 5 : 0;
                rc.reset(*world);
                rc.upsideDown = rc.stuck = 0;
                rc.pose();
            }
            if (!piloted(i)) {
                rc.pilot.track(rc.body.position);
            }
        }
    }

    // the player back on the route
    void resetPlayer() {
        Racer &player = racers[0];
        player.pilot.track(player.body.position);
        player.reset(*world);
        player.pose();
    }
};

// The callbacks of the APP traversal take any function of a node. These are objects with an operator(): a class keeps what
// the callback needs (the race, the index of the car), and the graph calls it like a function.
struct CarStep {
    Race *race;
    size_t index;
    void operator()(r4::scene::Node &) const {
        race->stepRacer(index);
    }
};

struct CarContacts {
    Race *race;
    void operator()(r4::scene::Node &) const {
        race->collide();
    }
};

// the instruments of the F3 simulator of Macau (models/*.flt): digits of seven segments (OpenFlight switches, a mask for each
// figure), a bar of the rpm, the gear (auto), the time of the lap, the map with a mark for each car (DOF nodes moved on it)
struct Hud {
    std::shared_ptr<r4::scene::Group> root;
    std::vector<std::shared_ptr<r4::scene::Switch>> kmh;  // the hundreds first
    std::vector<std::shared_ptr<r4::scene::Switch>> rpm;  // the ten thousands first
    std::vector<std::shared_ptr<r4::scene::Switch>> time; // minutes, tens of seconds, seconds, tenths
    std::shared_ptr<r4::scene::Switch> bar;
    std::shared_ptr<r4::scene::Switch> gear;
    std::vector<r4::scene::NodePtr> marks; // the player, then the others
    Vec3 worldMin{0.0f};                   // the box of the route in the world, and of the map
    Vec3 worldMax{0.0f};
    Vec3 mapMin{0.0f};
    Vec3 mapMax{0.0f};
    // a model on the screen: x from 0 left to 1 right, y from 0 bottom to 1 top, its height
    struct Item {
        r4::scene::NodePtr place;
        Vec3 center;  // of its bounds
        float radius; // of its bounds
        Mat4 turn;    // to face the screen
        float x, y, height;
    };
    std::vector<Item> items;

    static std::shared_ptr<r4::scene::Switch> switchOf(const r4::scene::NodePtr &n, const char *name) {
        return n ? std::dynamic_pointer_cast<r4::scene::Switch>(n->findChild(name)) : nullptr;
    }
    // a model of the instruments, its place (x from 0 left to 1 right, y from 0 bottom to 1 top) and its height on the screen
    r4::scene::NodePtr add(r4::render::Renderer &renderer, const std::string &path, float x, float y, float height, std::shared_ptr<r4::assets::Model> *keep = nullptr) {
        std::string error;
        auto model = r4::assets::loadModel(path, &error);
        if (!model) {
            return nullptr;
        }
        auto node = renderer.upload(*model);
        auto place = r4::scene::make<r4::scene::Group>();
        place->addChild(node);
        root->addChild(place);
        const r4::Sphere s = node->bounds();
        items.push_back({place, s.center, std::max(s.radius, 1e-9f), Mat4(1.0f), x, y, height});
        if (keep) {
            *keep = model;
        }
        return node;
    }
    bool load(r4::render::Renderer &renderer, const std::string &models, const r4::render::CameraPath &route) {
        root = r4::scene::make<r4::scene::Group>();
        auto k = add(renderer, models + "kmh.flt", 0.36f, 0.1f, 0.16f);
        auto r = add(renderer, models + "rpm.flt", 0.6f, 0.11f, 0.2f);
        auto g = add(renderer, models + "gear.flt", 0.83f, 0.1f, 0.14f);
        auto t = add(renderer, models + "time.flt", 0.84f, 0.92f, 0.16f);
        std::shared_ptr<r4::assets::Model> mapModel;
        auto m = add(renderer, models + "map.flt", 0.86f, 0.62f, 0.4f, &mapModel);
        for (const char *d : {"digit3", "digit2", "digit1"}) {
            kmh.push_back(switchOf(k, d));
        }
        for (const char *d : {"digit5", "digit4", "digit3", "digit2", "digit1"}) {
            rpm.push_back(switchOf(r, d));
        }
        for (const char *d : {"digit3", "digit2", "digit1", "digit0"}) {
            time.push_back(switchOf(t, d));
        }
        bar = switchOf(r, "analog");
        gear = switchOf(g, "digit1");
        // the map lies in its XY plane: turned up to face the screen; its box and the box of the route make the scale
        if (m) {
            items.back().turn = r4::rotate(r4::kPi / 2, {1, 0, 0});
            for (const char *c : {"trans", "c1", "c2", "c3", "c4"}) {
                marks.push_back(m->findChild(c));
            }
            mapMin = Vec3(1e30f);
            mapMax = Vec3(-1e30f);
            for (const r4::assets::Mesh &mesh : mapModel->meshes) {
                for (const r4::assets::Vertex &v : mesh.vertices) {
                    mapMin = r4::min(mapMin, v.position);
                    mapMax = r4::max(mapMax, v.position);
                }
            }
            worldMin = Vec3(1e30f);
            worldMax = Vec3(-1e30f);
            for (const Vec3 &p : route.points()) {
                worldMin = r4::min(worldMin, p);
                worldMax = r4::max(worldMax, p);
            }
        }
        return !items.empty();
    }
    // a mark on the map: the point of the world in the box of the map
    Vec3 onMap(Vec3 p) const {
        const Vec3 ws = worldMax - worldMin;
        const Vec3 ms = mapMax - mapMin;
        const float k = std::min(ms.x / std::max(ws.x, 1e-6f), ms.y / std::max(ws.y, 1e-6f));
        const Vec3 wc = (worldMin + worldMax) * 0.5f;
        const Vec3 mc = (mapMin + mapMax) * 0.5f;
        return {mc.x + (p.x - wc.x) * k, mc.y + (p.y - wc.y) * k, 0};
    }
    static void digits(const std::vector<std::shared_ptr<r4::scene::Switch>> &sw, int value, bool blankZeros) {
        for (size_t i = 0; i < sw.size(); i++) {
            int place = 1;
            for (size_t k = i + 1; k < sw.size(); k++) {
                place *= 10;
            }
            const int figure = value / place % 10;
            if (sw[i]) {
                sw[i]->setValue(blankZeros && value < place && i + 1 < sw.size() ? 10 : figure);
            }
        }
    }
    void update(float speed, int gearIndex, float rpmValue, float lapSeconds, const std::vector<Vec3> &cars) {
        digits(kmh, (int)std::min(std::fabs(speed) * 3.6f, 999.0f), true);
        digits(rpm, (int)std::min(rpmValue, 99999.0f), true);
        if (bar) {
            bar->setValue(std::clamp((int)(rpmValue / 8000 * 24), 0, 24));
        }
        if (gear) {
            gear->setValue(10 + gearIndex); // the masks of the automatic gearbox: 10 R, 11 to 16 the gears, 17 N
        }
        const int tenths = (int)(lapSeconds * 10);
        const int value = std::min(tenths / 600, 9) * 1000 + tenths / 10 % 60 * 10 + tenths % 10;
        digits(time, value, false);
        for (size_t i = 0; i < marks.size() && i < cars.size(); i++) {
            if (marks[i]) {
                marks[i]->setMatrix(r4::translate(onMap(cars[i])));
            }
        }
    }
    // the camera of the screen: x from 0 to aspect, y (the Z of the models) from 0 to 1, looking at +Y; the items in place
    void layout(r4::render::Camera &camera, float aspect) {
        for (const Item &it : items) {
            const float k = it.height / (2 * it.radius);
            it.place->setMatrix(r4::translate({it.x * aspect, 0, it.y}) * r4::scale({k, k, k}) * it.turn * r4::translate(-it.center));
        }
        camera.position = {0, -1, 0};
        camera.view = glm::lookAt(Vec3(0, -1, 0), Vec3(0, 0, 0), Vec3(0, 0, 1));
        camera.projection = glm::ortho(0.0f, aspect, 0.0f, 1.0f, 0.01f, 10.0f);
        camera.znear = 0.01f;
        camera.zfar = 10;
    }
};

// the gear of an automatic gearbox of 6 speeds and the rpm, from the speed (m/s); -1 reverse
void gearbox(float speed, int &gear, float &rpm) {
    const float top[6] = {19, 29, 39, 49, 58, 75}; // m/s at 7000 rpm in each gear
    if (speed < -0.5f) {
        gear = -1;
        rpm = 1500 + 7000 * -speed / top[0];
        return;
    }
    gear = 1;
    while (gear < 6 && speed > top[gear - 1] * 0.95f) {
        gear++;
    }
    rpm = std::max(1500.0f, 7000 * speed / top[gear - 1]);
}

// the options that the keys and the panel change
struct Options {
    bool cockpit = false;
    bool showGui = true;
    bool showHud = true;
    bool others = true;
    bool shadows = false; // the shadows of the sun (-shadows)
};

// the times of the last frames, for the panel
struct Stats {
    int steps = 0;
    double physicsMs = 0;
    double renderMs = 0;
};

// the pedals of the keyboard go down in 0.3 s and up in 0.1 s, as a foot
struct Pedals {
    float throttle = 0;
    float brake = 0;
};

// the lap of the player: the route once more
struct Lap {
    float start = 0; // where the lap started, along the route
    float time = 0;
    float last = 0;

    void update(float dt, float along, const r4::render::CameraPath &route) {
        time += dt;
        if (route.closed() && along - start >= route.length()) {
            start += route.length();
            last = time;
            time = 0;
        }
    }
};

// a key pressed
void onKey(const SDL_Event &e, Options &options, Race &race) {
    if (e.type != SDL_KEYDOWN || e.key.repeat) {
        return;
    }
    switch (e.key.keysym.scancode) {
    case SDL_SCANCODE_M:
        race.autoPilot = !race.autoPilot;
        break;
    case SDL_SCANCODE_C:
        options.cockpit = !options.cockpit;
        break;
    case SDL_SCANCODE_H:
        options.showHud = !options.showHud;
        break;
    case SDL_SCANCODE_R:
        race.resetPlayer();
        break;
    default:
        if (e.key.keysym.sym == SDLK_F1) {
            options.showGui = !options.showGui;
        }
        break;
    }
}

// what the driver asks: the keys (through the pedals) and the game controller; touched: a drive key or the controller is used
Controls readControls(SDL_GameController *pad, Pedals &pedals, float dt, bool &touched) {
    const Uint8 *keys = SDL_GetKeyboardState(nullptr);
    const bool gas = keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W];
    const bool stop = keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S];
    pedals.throttle += std::clamp((gas ? 1.0f : 0.0f) - pedals.throttle, -dt / 0.1f, dt / 0.3f);
    pedals.brake += std::clamp((stop ? 1.0f : 0.0f) - pedals.brake, -dt / 0.1f, dt / 0.3f);
    Controls in;
    in.throttle = pedals.throttle;
    in.brake = pedals.brake;
    in.steer = (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A] ? 1.0f : 0.0f) - (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D] ? 1.0f : 0.0f);
    if (pad) {
        const float x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
        if (std::fabs(x) > 0.1f) {
            in.steer = -x;
        }
        in.throttle = std::max(in.throttle, SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) / 32767.0f);
        in.brake = std::max(in.brake, SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) / 32767.0f);
    }
    touched = gas || stop || in.steer != 0 || in.throttle > 0.05f || in.brake > 0.05f;
    return in;
}

// the camera: behind the car (it follows with a delay), or the head of the driver
void placeCamera(r4::render::Viewer &viewer, const Car &body, bool cockpit, Vec3 &chaseEye, float dt) {
    if (cockpit) {
        viewer.setEye(r4::transformPoint(body.matrix(), {0, 0.15f, 0.85f}));
        const Vec3 f = body.forward();
        viewer.setAngles(r4::axes::headingOf(f), r4::axes::pitchOf(f), r4::degrees(std::asin(std::clamp(-body.right().z, -1.0f, 1.0f))));
        return;
    }
    const Vec3 back = body.forward() - Vec3(0, 0, body.forward().z);
    const Vec3 want = body.position - r4::normalize(back) * 7.0f + Vec3(0, 0, 2.2f);
    chaseEye += (want - chaseEye) * (1 - std::exp(-dt * 5));
    const Vec3 look = r4::normalize(body.position + Vec3(0, 0, 0.6f) - chaseEye);
    viewer.setEye(chaseEye);
    viewer.setAngles(r4::axes::headingOf(look), r4::axes::pitchOf(look), 0);
}

// the panel: the state of the car, the options, the settings of the player, the times of the frame
void drawPanel(example::Window &win, Options &options, Race &race, const Lap &lap, const Stats &stats, int gear, float rpm) {
    Racer &player = race.racers[0];
    const Car &body = player.body;
    r4::ui::Context &gui = win.beginGui();
    gui.beginPanel("drive", {0, 0, 270, (float)win.pointHeight}, "drive");
    gui.message("arrows or W A S D: drive\nM: auto pilot, C: camera, H: instruments\nR: back on the route, F1: panel");
    char text[256];
    std::snprintf(text, sizeof text, "%.0f km/h  gear %d  %.0f rpm  %s\nlap %.1f s, last %.1f s\ndrift %.0f deg, steer %.0f deg", std::fabs(body.speed()) * 3.6f, gear, rpm, race.autoPilot ? "auto pilot" : "driver", lap.time, lap.last, r4::degrees(body.drift), r4::degrees(body.steer));
    gui.message(text);
    gui.toggle("Auto Pilot (M)", race.autoPilot);
    gui.toggle("Cockpit (C)", options.cockpit);
    gui.toggle("Instruments (H)", options.showHud);
    gui.toggle("The Other Cars", options.others);
    gui.toggle("Shadows", options.shadows);
    gui.toggle("Traction Control", player.settings.tractionControl);
    gui.slider("Power (kW)", player.settings.power, 40, 400, "%.0f");
    gui.slider("Grip", player.settings.grip, 0.5f, 2.5f, "%.2f");
    gui.slider("Downforce (Cl A)", player.settings.downforceArea, 0, 5, "%.1f");
    if (gui.slider("Mass (kg)", player.settings.mass, 300, 1500, "%.0f")) {
        player.body.inverseInertia = inverseBoxInertia(player.settings.mass, player.body.shape.size);
    }
    gui.slider("Suspension (N/m)", player.settings.spring, 10000, 100000, "%.0f");
    gui.slider("Steering (rad)", player.settings.maxSteer, 0.1f, 0.6f, "%.2f");
    if (gui.button("Back on the Route (R)")) {
        race.resetPlayer();
    }
    std::snprintf(text, sizeof text, "app: %d steps of %.1f ms, %zu cars\n  physics + ISECT %.2f ms\n  %d queries a step, %d walls\nrender: %.2f ms", stats.steps, kStep * 1000, race.count, stats.physicsMs, stats.steps ? race.queries / stats.steps : 0, body.contacts, stats.renderMs);
    gui.message(text);
    gui.endPanel();
    win.endGui();
}

// the scene, then the instruments over it (no clear, unlit, an orthographic camera)
void drawFrame(r4::render::Renderer &renderer, example::Window &win, r4::scene::Node &root, const r4::render::Camera &camera, Hud *hud) {
    renderer.render(root, camera, 0, 0, win.width, win.height);
    if (hud) {
        r4::render::Camera hudCamera;
        hud->layout(hudCamera, win.height > 0 ? (float)win.width / win.height : 1);
        r4::render::RenderOptions &o = renderer.options();
        const r4::render::RenderOptions keep = o;
        o.clear = false;
        o.lighting = false;
        o.shadows = false;
        renderer.render(*hud->root, hudCamera, 0, 0, win.width, win.height);
        o = keep;
    }
}

// the first argument that is not an option (-frames N, -car file)
std::string fileArgument(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "-frames" || std::string(argv[i]) == "-car") {
            i++;
        } else if (argv[i][0] != '-') {
            return argv[i];
        }
    }
    return {};
}

// the value of an option, else empty
std::string optionArgument(int argc, char **argv, const char *option) {
    for (int i = 1; i + 1 < argc; i++) {
        if (std::string(argv[i]) == option) {
            return argv[i + 1];
        }
    }
    return {};
}

bool fileExists(const std::string &path) {
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        std::fclose(f);
        return true;
    }
    return false;
}

// the town of data/openflight (ville_with_sky.flt), from the current folder or the folder of the program; empty if not found
std::string findTown() {
    std::string base;
    if (char *b = SDL_GetBasePath()) {
        base = b;
        SDL_free(b);
    }
    const char *tries[] = {"data/openflight/", "samples/openflight/", "../data/openflight/", "../../data/openflight/"};
    for (const std::string &dir : {std::string(), base}) {
        for (const char *t : tries) {
            if (fileExists(dir + t + "ville_with_sky.flt")) {
                return dir + t + "ville_with_sky.flt";
            }
        }
    }
    return {};
}

// the circuit of the file and its route (the host route of its *PF comments, else the path of perfly beside it: circuit.path),
// else the ring; models: the folder of the cars and of the instruments
bool loadCircuit(r4::render::Renderer &renderer, const std::string &file, r4::scene::Group &world, r4::render::CameraPath &route, std::string &models) {
    if (file.empty()) {
        Pilot ring;
        makeRing(renderer, world, ring);
        route = ring.path;
        return true;
    }
    std::string error;
    auto circuit = r4::assets::loadModel(file, &error);
    if (!circuit) {
        std::fprintf(stderr, "drive: %s\n", error.c_str());
        return false;
    }
    // Macau: its barriers have one side; in a turn, the eye sees the back of the ones beyond the turn. Draw the back faces
    // (as the key B of cperfly_drive).
    std::string name = file.substr(file.find_last_of("/\\") + 1);
    std::transform(name.begin(), name.end(), name.begin(), ::tolower);
    if (name == "macau.cflt") {
        for (r4::assets::Material &m : circuit->materials) {
            m.doubleSided = true;
        }
    }
    world.addChild(renderer.upload(*circuit));
    for (const r4::assets::Route &r : circuit->routes) {
        if (r.host && r.points.size() > 2) {
            std::vector<r4::render::CameraPath::Waypoint> points;
            for (const r4::assets::RoutePoint &p : r.points) {
                points.push_back({r4::transformPoint(r.toModel, p.position), p.speed});
            }
            route.setWaypoints(points, r.closed);
            break;
        }
    }
    const size_t dot = file.find_last_of('.');
    const std::string pathFile = (dot == std::string::npos ? file : file.substr(0, dot)) + ".path";
    if (route.empty() && fileExists(pathFile) && !route.load(pathFile, &error)) {
        std::fprintf(stderr, "drive: %s\n", error.c_str());
    }
    const size_t slash = file.find_last_of("/\\");
    models = (slash == std::string::npos ? "" : file.substr(0, slash + 1)) + "models/";
    return true;
}

// the player (car2 of Macau) at the back of the grid, the others (car3, car4) ahead of it, in two lanes; each its own copy of
// its model, so that its wheels spin on their own. With carFile, all of them are this model (its body in their colors) and
// take its shape. Each car is a node under cars, with its APP callback.
void makeRacers(r4::render::Renderer &renderer, Race &race, r4::scene::Group &cars, const r4::render::CameraPath &route, const std::string &models, const std::string &carFile) {
    const char *carFiles[5] = {"car2.flt", "car3.flt", "car4.flt", "car3.flt", "car4.flt"};
    const Vec4 colors[5] = {{0.15f, 0.3f, 0.85f, 1}, {0.85f, 0.2f, 0.15f, 1}, {0.95f, 0.8f, 0.1f, 1}, {0.2f, 0.7f, 0.3f, 1}, {0.9f, 0.9f, 0.9f, 1}};
    race.racers.resize(5);
    for (size_t i = 0; i < race.racers.size(); i++) {
        Racer &rc = race.racers[i];
        r4::scene::NodePtr car;
        std::string error;
        if (!carFile.empty()) {
            if (auto m = r4::assets::loadModel(carFile, &error)) {
                // the body (the node caisse, the roof shares its material) in the color of the car
                for (const r4::assets::Node &n : m->nodes) {
                    if (n.name == "caisse") {
                        for (int mi : n.meshes) {
                            const int mat = m->meshes[mi].material;
                            if (mat >= 0 && mat < (int)m->materials.size()) {
                                m->materials[mat].diffuse = colors[i];
                            }
                        }
                    }
                }
                rc.body.shape = shapeOf(*m);
                car = renderer.upload(*m);
            } else {
                std::fprintf(stderr, "drive: %s\n", error.c_str());
            }
        }
        if (!car && !models.empty()) {
            if (auto m = r4::assets::loadModel(models + carFiles[i], &error)) {
                car = renderer.upload(*m);
                rc.frontWheels = car->findChild("g15");
                rc.rearWheels = car->findChild("g16");
            }
        }
        if (!car) {
            car = makeBoxCar(renderer, colors[i], rc.frontWheels, rc.rearWheels);
        }
        rc.frontRest = rc.frontWheels ? rc.frontWheels->matrix() : Mat4(1.0f);
        rc.rearRest = rc.rearWheels ? rc.rearWheels->matrix() : Mat4(1.0f);
        rc.place = r4::scene::make<r4::scene::Group>();
        rc.place->addChild(car);
        rc.place->setIsectMask(0); // the cars are not ground nor walls
        rc.place->setAppCallbacks(CarStep{&race, i});
        cars.addChild(rc.place);
        rc.pilot.path = route;
        rc.pilot.s = 9.0f * (float)i;
        rc.pilot.lane = i == 0 ? 0 : i % 2 ? 1.2f : -1.2f;
        // the others are a little slower, each its own pace
        rc.settings.grip = i == 0 ? 1.6f : 1.45f + 0.04f * (float)i;
        setupCar(rc.body, rc.settings);
        rc.reset(*race.world);
        rc.pose();
    }
    cars.setAppCallbacks(nullptr, CarContacts{&race});
}

} // namespace

int main(int argc, char **argv) {
    example::Window win;
    if (!win.open("drive", argc, argv)) {
        return 1;
    }
    SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    SDL_GameController *pad = nullptr;
    for (int i = 0; i < SDL_NumJoysticks() && !pad; i++) {
        if (SDL_IsGameController(i)) {
            pad = SDL_GameControllerOpen(i);
        }
    }

    r4::render::Renderer renderer(*win.device);
    r4::render::Environment &env = renderer.environment();
    env.lightDirection = r4::normalize(Vec3{0.4f, 0.5f, -0.75f});
    env.ambient = {0.45f, 0.45f, 0.5f};
    // dark green: the sky is in the circuit, the clear color is seen under the ground
    env.clearColor = {0.1f, 0.2f, 0.08f, 1};

    // the graph: the world (the decor, nothing to update: APP skips it) and the cars (each with its APP callback)
    auto root = r4::scene::make<r4::scene::Group>();
    auto world = r4::scene::make<r4::scene::Group>();
    auto cars = r4::scene::make<r4::scene::Group>();
    world->setAppMask(0);
    root->addChild(world);
    root->addChild(cars);

    r4::render::CameraPath route;
    std::string models;
    // without a circuit: the town of data/openflight and its car, else the ring
    std::string circuit = fileArgument(argc, argv);
    std::string carFile = optionArgument(argc, argv, "-car");
    if (circuit.empty()) {
        circuit = findTown();
        const std::string voiture = circuit.substr(0, circuit.find_last_of("/\\") + 1) + "voiture.flt";
        if (!circuit.empty() && carFile.empty() && fileExists(voiture)) {
            carFile = voiture;
        }
    }
    if (!loadCircuit(renderer, circuit, *world, route, models)) {
        return 1;
    }
    if (route.empty()) {
        std::vector<r4::render::CameraPath::Waypoint> line = {{{0, 0, 0}, 30}, {{0, 1000, 0}, 30}};
        route.setWaypoints(line, false);
    }
    Race race;
    race.world = world.get();
    makeRacers(renderer, race, *cars, route, models, carFile);
    const Racer &player = race.racers[0];

    Hud hud;
    const bool hasHud = !models.empty() && hud.load(renderer, models, route);

    r4::render::Viewer viewer;
    viewer.world = world.get();
    viewer.setMode(r4::render::Viewer::Mode::FLY);
    viewer.fov = 55;
    r4::render::Camera camera;
    Options options;
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "-shadows") {
            options.shadows = true;
        }
    }
    // the shadows in meters: the map over 150 m of the view, the casters up to 1 km towards the sun
    renderer.options().shadowDistance = 150;
    renderer.options().shadowCasterReach = 1000;
    Stats stats;
    Pedals pedals;
    Lap lap;
    lap.start = player.pilot.s;
    Vec3 chaseEye = player.body.position - player.body.forward() * 7.0f + Vec3(0, 0, 2.5f);
    r4::scene::FixedStep fixedStep(kStep);

    auto last = std::chrono::steady_clock::now();
    while (win.poll()) {
        for (const SDL_Event &e : win.events) {
            onKey(e, options, race);
        }
        const auto now = std::chrono::steady_clock::now();
        const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
        last = now;

        // ---- APP: the controls, then the steps of the simulation at the fixed step. Each step is one APP traversal: the
        // callback of each car runs its step (ISECT inside), then the callback of the group pushes apart the cars that touch.
        bool touched = false;
        race.driver = readControls(pad, pedals, dt, touched);
        if (touched) {
            race.autoPilot = false; // the driver takes over
        }
        race.setCount(options.others ? race.racers.size() : 1);
        race.queries = 0;
        const auto t0 = std::chrono::steady_clock::now();
        stats.steps = fixedStep.advance(dt);
        for (int i = 0; i < stats.steps; i++) {
            r4::scene::app(*root, 0xffffffffu);
        }
        race.checkCars(dt);
        lap.update(dt, player.pilot.s, route);
        stats.physicsMs = stats.physicsMs * 0.9 + 0.1 * std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

        // ---- the camera and the instruments
        placeCamera(viewer, player.body, options.cockpit, chaseEye, dt);
        int gear;
        float rpm;
        gearbox(player.body.speed(), gear, rpm);
        if (hasHud) {
            std::vector<Vec3> positions;
            for (size_t i = 0; i < race.racers.size(); i++) {
                positions.push_back(i < race.count ? race.racers[i].body.position : Vec3(1e9f));
            }
            hud.update(player.body.speed(), gear < 0 ? 0 : gear, rpm, lap.time, positions);
        }
        if (options.showGui) {
            drawPanel(win, options, race, lap, stats, gear, rpm);
        }

        // ---- CULL and DRAW: the renderer
        const auto t1 = std::chrono::steady_clock::now();
        viewer.apply(camera, win.height > 0 ? (float)win.width / win.height : 1);
        renderer.options().shadows = options.shadows;
        drawFrame(renderer, win, *root, camera, hasHud && options.showHud ? &hud : nullptr);
        if (options.showGui) {
            win.drawGui();
        }
        stats.renderMs = stats.renderMs * 0.9 + 0.1 * std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        win.swap();
    }
    if (pad) {
        SDL_GameControllerClose(pad);
    }
    return 0;
}
