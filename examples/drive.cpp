// drive - a car on a circuit: the app (the input, a small physics engine at a fixed step), ISECT (the wheels and the walls ask
// the graph where the ground is) and the rendering (a chase or a cockpit camera), each in its own part of the frame.
// Usage: drive [circuit.flt or .cflt]. With the circuit of Macau of the SGI demos (Macau/macau.cflt), the car is
// Macau/models/car2.flt; without a file, a ring of walls made in code and a box car.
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
#include "r4/scene/isect.h"
#include "r4/scene/node.h"

#include <chrono>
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
};

struct Wheel {
    Vec3 center; // at rest, from the center of mass, in the car
    float radius = 0.21f;
    bool front = false;
    float compression = 0; // m, of the last step
    float spin = 0;        // radians, for the drawing
    bool contact = false;
};

struct Car {
    Vec3 position{0.0f}; // the center of mass
    Mat3 rotation{1.0f}; // columns: right, forward, up
    Vec3 velocity{0.0f};
    Vec3 spin{0.0f};               // the angular velocity, radians a second
    float steer = 0;               // radians, of the front wheels
    Vec3 centerOfMass{0, 0, 0.3f}; // in the model (its origin on the ground)
    Mat3 inverseInertia{1.0f};     // in the car
    Wheel wheels[4];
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

// the wheels of an F3 (car2 of Macau): the front axle at y 0.98, the rear at -0.97, the centers 0.25 above the ground
void setupCar(Car &car, const Settings &set) {
    car.inverseInertia = inverseBoxInertia(set.mass, {1.6f, 3.1f, 0.6f});
    const float z = 0.25f - car.centerOfMass.z;
    const Vec3 at[4] = {{-0.58f, 0.98f, z}, {0.58f, 0.98f, z}, {-0.67f, -0.97f, z}, {0.67f, -0.97f, z}};
    for (int i = 0; i < 4; i++) {
        car.wheels[i].center = at[i];
        car.wheels[i].front = i < 2;
    }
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

    // the steering goes to its target at 2 radians a second; less of it at a speed
    const float target = in.steer * set.maxSteer / (1 + std::fabs(along) / 25);
    car.steer += std::clamp(target - car.steer, -2 * h, 2 * h);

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
            longitudinal += drive / 2;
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
    const Vec3 edges[8] = {{0, 1.7f, z}, {-0.75f, 1.4f, z}, {0.75f, 1.4f, z}, {-0.85f, 0, z}, {0.85f, 0, z}, {-0.8f, -1.3f, z}, {0.8f, -1.3f, z}, {0, -1.45f, z}};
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
    float s = 0; // the point of the route nearest to the car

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
        const Vec3 d = path.at(s + ahead).point - car.position;
        const float x = glm::dot(d, car.right());
        const float angle = std::atan2(2 * 1.95f * x, ahead * ahead); // the wheelbase: 1.95 m
        Controls c;
        c.steer = std::clamp(-angle / set.maxSteer * (1 + v / 25), -1.0f, 1.0f);
        // the speed: what the turns ahead allow (1 g across), braking at 1 g to them; the speed of the route
        const float lateral = 1.0f * kGravity;
        float want = std::max(path.at(s + ahead).speed, 15.0f);
        for (float k = 0; k <= 150; k += 5) {
            const float c2 = std::max(curvature(s + k), 1e-4f);
            want = std::min(want, std::sqrt(lateral / c2 + 2 * lateral * k));
        }
        const float e = want - v;
        c.throttle = std::clamp(e * 0.4f, 0.0f, 1.0f);
        c.brake = v > 1 ? std::clamp(-e * 0.3f, 0.0f, 1.0f) : 0.0f; // stopped, the brake would reverse
        return c;
    }
};

// the ring of the circuit made in code: a ground, two walls of red and white blocks, a route along the middle
void makeRing(r4::render::Renderer &renderer, r4::scene::Group &world, Pilot &pilot) {
    auto ground = r4::scene::make<r4::scene::Geode>();
    ground->addDrawable(example::drawable(renderer, example::ground(900), {0.35f, 0.5f, 0.3f, 1}));
    world.addChild(ground);
    const float straight = 160;
    const float radius = 70;
    auto centerAt = [&](float t, Vec3 &dir) {
        // a stadium: t from 0 to 1 along the middle line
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
    };
    const int blocks = 160;
    const auto red = example::drawable(renderer, example::box({4.1f, 0.6f, 1}), {0.8f, 0.15f, 0.1f, 1});
    const auto white = example::drawable(renderer, example::box({4.1f, 0.6f, 1}), {0.9f, 0.9f, 0.9f, 1});
    std::vector<r4::render::CameraPath::Waypoint> points;
    for (int i = 0; i < blocks; i++) {
        Vec3 dir;
        const Vec3 c = centerAt((i + 0.5f) / blocks, dir);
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
r4::scene::NodePtr makeBoxCar(r4::render::Renderer &renderer, r4::scene::NodePtr &frontWheels, r4::scene::NodePtr &rearWheels) {
    auto car = r4::scene::make<r4::scene::Group>();
    auto body = r4::scene::make<r4::scene::Geode>();
    body->addDrawable(example::drawable(renderer, example::box({1.2f, 3.0f, 0.45f}), {0.15f, 0.3f, 0.85f, 1}));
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
    env.clearColor = {0.55f, 0.7f, 0.9f, 1};
    auto root = r4::scene::make<r4::scene::Group>();
    auto world = r4::scene::make<r4::scene::Group>();
    root->addChild(world);

    // the circuit, its route and its car; else the ring and the box car
    Pilot pilot;
    r4::scene::NodePtr car;
    r4::scene::NodePtr frontWheels;
    r4::scene::NodePtr rearWheels;
    std::string error;
    std::shared_ptr<r4::assets::Model> circuit;
    // the file: the first argument that is not an option (-frames N)
    std::string file;
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "-frames") {
            i++;
        } else if (argv[i][0] != '-') {
            file = argv[i];
            break;
        }
    }
    if (!file.empty()) {
        circuit = r4::assets::loadModel(file, &error);
        if (!circuit) {
            std::fprintf(stderr, "drive: %s\n", error.c_str());
            return 1;
        }
        world->addChild(renderer.upload(*circuit));
        for (const r4::assets::Route &r : circuit->routes) {
            if (r.host && r.points.size() > 2) {
                std::vector<r4::render::CameraPath::Waypoint> points;
                for (const r4::assets::RoutePoint &p : r.points) {
                    points.push_back({r4::transformPoint(r.toModel, p.position), p.speed});
                }
                pilot.path.setWaypoints(points, r.closed);
                break;
            }
        }
        const size_t slash = file.find_last_of("/\\");
        const std::string dir = slash == std::string::npos ? "" : file.substr(0, slash + 1);
        if (auto carModel = r4::assets::loadModel(dir + "models/car2.flt", &error)) {
            car = renderer.upload(*carModel);
            frontWheels = car->findChild("g15");
            rearWheels = car->findChild("g16");
        }
    } else {
        makeRing(renderer, *world, pilot);
    }
    if (pilot.path.empty()) {
        std::vector<r4::render::CameraPath::Waypoint> line = {{{0, 0, 0}, 30}, {{0, 1000, 0}, 30}};
        pilot.path.setWaypoints(line, false);
    }
    if (!car) {
        car = makeBoxCar(renderer, frontWheels, rearWheels);
    }
    const Mat4 frontRest = frontWheels ? frontWheels->matrix() : Mat4(1.0f);
    const Mat4 rearRest = rearWheels ? rearWheels->matrix() : Mat4(1.0f);
    auto carPlace = r4::scene::make<r4::scene::Group>();
    carPlace->addChild(car);
    carPlace->setIsectMask(0); // the car never hits itself
    root->addChild(carPlace);

    Settings settings;
    Car body;
    setupCar(body, settings);
    auto reset = [&]() {
        const r4::render::CameraPath::Sample a = pilot.path.at(pilot.s);
        placeCar(body, *world, a.point, a.direction);
    };
    reset();

    r4::render::Viewer viewer;
    viewer.world = world.get();
    viewer.setMode(r4::render::Viewer::Mode::FLY);
    viewer.fov = 55;
    r4::render::Camera camera;
    bool autoPilot = true;
    bool cockpit = false;
    bool showGui = true;
    Vec3 chaseEye = body.position - body.forward() * 7.0f + Vec3(0, 0, 2.5f);
    float upsideDown = 0;
    float stuck = 0;
    float accumulator = 0;
    double physicsMs = 0;
    double renderMs = 0;
    int steps = 0;

    auto last = std::chrono::steady_clock::now();
    while (win.poll([&](const SDL_Event &e) {
        if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            switch (e.key.keysym.scancode) {
            case SDL_SCANCODE_M:
                autoPilot = !autoPilot;
                break;
            case SDL_SCANCODE_C:
                cockpit = !cockpit;
                break;
            case SDL_SCANCODE_R:
                pilot.track(body.position);
                reset();
                break;
            default:
                if (e.key.keysym.sym == SDLK_F1) {
                    showGui = !showGui;
                }
                break;
            }
        }
    })) {
        const auto now = std::chrono::steady_clock::now();
        const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
        last = now;

        // ---- the app: the controls, then the physics at its fixed step (ISECT inside)
        Controls in;
        const Uint8 *keys = SDL_GetKeyboardState(nullptr);
        in.throttle = keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W] ? 1.0f : 0.0f;
        in.brake = keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S] ? 1.0f : 0.0f;
        in.steer = (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A] ? 1.0f : 0.0f) - (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D] ? 1.0f : 0.0f);
        if (pad) {
            const float x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
            if (std::fabs(x) > 0.1f) {
                in.steer = -x;
            }
            in.throttle = std::max(in.throttle, SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) / 32767.0f);
            in.brake = std::max(in.brake, SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) / 32767.0f);
        }
        if (in.throttle > 0 || in.brake > 0 || in.steer != 0) {
            autoPilot = false; // the driver takes over
        }
        const auto t0 = std::chrono::steady_clock::now();
        accumulator += dt;
        steps = 0;
        while (accumulator >= kStep && steps < 8) {
            const Controls c = autoPilot ? pilot.drive(body, settings) : in;
            stepCar(body, *world, c, settings, kStep);
            accumulator -= kStep;
            steps++;
        }
        accumulator = std::min(accumulator, kStep);
        // upside down for 2 s, or fallen: back on the route
        upsideDown = body.up().z < 0.3f ? upsideDown + dt : 0;
        // the auto pilot against a wall for 2 s: on the route, a little ahead
        stuck = autoPilot && std::fabs(body.speed()) < 0.5f ? stuck + dt : 0;
        if (upsideDown > 2 || stuck > 2 || body.position.z < pilot.path.at(pilot.s).point.z - 100) {
            pilot.track(body.position);
            pilot.s += stuck > 2 ? 5 : 0;
            reset();
            upsideDown = stuck = 0;
        }
        if (!autoPilot) {
            pilot.track(body.position);
        }
        physicsMs = physicsMs * 0.9 + 0.1 * std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

        // the graph follows the physics: the car, its wheels
        carPlace->setMatrix(body.matrix());
        spinWheels(frontWheels, frontRest, 0.98f, body.wheels[0].spin);
        spinWheels(rearWheels, rearRest, -0.97f, body.wheels[2].spin);

        // ---- the camera: behind the car (it follows with a delay), or the head of the driver
        if (cockpit) {
            viewer.setEye(r4::transformPoint(body.matrix(), {0, 0.15f, 0.85f}));
            const Vec3 f = body.forward();
            viewer.setAngles(r4::axes::headingOf(f), r4::axes::pitchOf(f), r4::degrees(std::asin(std::clamp(-body.right().z, -1.0f, 1.0f))));
        } else {
            const Vec3 back = body.forward() - Vec3(0, 0, body.forward().z);
            const Vec3 want = body.position - r4::normalize(back) * 7.0f + Vec3(0, 0, 2.2f);
            chaseEye += (want - chaseEye) * (1 - std::exp(-dt * 5));
            const Vec3 look = r4::normalize(body.position + Vec3(0, 0, 0.6f) - chaseEye);
            viewer.setEye(chaseEye);
            viewer.setAngles(r4::axes::headingOf(look), r4::axes::pitchOf(look), 0);
        }

        if (showGui) {
            r4::ui::Context &gui = win.beginGui();
            gui.beginPanel("drive", {0, 0, 270, (float)win.pointHeight}, "drive");
            gui.message("arrows or W A S D: drive\nM: auto pilot, C: camera\nR: back on the route, F1: panel");
            char text[160];
            std::snprintf(text, sizeof text, "%.0f km/h   %s", std::fabs(body.speed()) * 3.6f, autoPilot ? "auto pilot" : "driver");
            gui.message(text);
            gui.toggle("Auto Pilot (M)", autoPilot);
            gui.toggle("Cockpit (C)", cockpit);
            gui.slider("Power (kW)", settings.power, 40, 400, "%.0f");
            gui.slider("Grip", settings.grip, 0.5f, 2.5f, "%.2f");
            gui.slider("Downforce (Cl A)", settings.downforceArea, 0, 5, "%.1f");
            gui.slider("Steering (rad)", settings.maxSteer, 0.1f, 0.6f, "%.2f");
            if (gui.button("Back on the Route (R)")) {
                pilot.track(body.position);
                reset();
            }
            std::snprintf(text, sizeof text, "app: %d steps of %.1f ms\n  physics + ISECT %.2f ms\n  %d queries a step, %d walls\nrender: %.2f ms", steps, kStep * 1000, physicsMs, body.queries, body.contacts, renderMs);
            gui.message(text);
            gui.endPanel();
            win.endGui();
        }

        // ---- the rendering
        const auto t1 = std::chrono::steady_clock::now();
        viewer.apply(camera, win.height > 0 ? (float)win.width / win.height : 1);
        renderer.render(*root, camera, 0, 0, win.width, win.height);
        if (showGui) {
            win.drawGui();
        }
        renderMs = renderMs * 0.9 + 0.1 * std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        win.swap();
    }
    if (pad) {
        SDL_GameControllerClose(pad);
    }
    return 0;
}
