# R4nkine Programmer's Guide

This guide describes the R4nkine library. You can read it from the start to the end. You can also read one chapter when you need it.

The structure of this guide follows the structure of the IRIS Performer Programmer's Guide. Performer has a scene graph, traversals, callbacks, loaders, a graphics state and geometry. R4nkine has the same concepts. Some Performer chapters do not apply to R4nkine. These chapters are not in this guide.

This guide is written in Simplified Technical English (ASD-STE100).

## Contents

- [About this guide](#about-this-guide)
- Part I: Introduction
  - [1. Introduction to R4nkine](#1-introduction-to-r4nkine)
  - [2. System architecture](#2-system-architecture)
  - [3. Getting started](#3-getting-started)
- Part II: The scene graph
  - [4. The scene graph](#4-the-scene-graph)
  - [5. Traversals and callbacks](#5-traversals-and-callbacks)
  - [6. Frame rate and level of detail](#6-frame-rate-and-level-of-detail)
- Part III: Assets and rendering
  - [7. Loaders and assets](#7-loaders-and-assets)
  - [8. Rendering and the graphics state](#8-rendering-and-the-graphics-state)
  - [9. The GPU layer](#9-the-gpu-layer)
  - [10. Overlays and post process](#10-overlays-and-post-process)
- Part IV: Other libraries
  - [11. The raster library](#11-the-raster-library)
  - [12. The user interface](#12-the-user-interface)
  - [13. Navigation: the standard viewer](#13-navigation-the-standard-viewer)
  - [14. Virtual reality](#14-virtual-reality)
- Part V: Tools and examples
  - [15. The viewer r4fly](#15-the-viewer-r4fly)
  - [16. Examples](#16-examples)
  - [17. Coding rules](#17-coding-rules)
- [Appendix A: Glossary](#appendix-a-glossary)

---

## About this guide

This guide uses these rules:

- A word in `code font` is a name in the source code.
- A code example uses the names in the headers that it lists.
- "Must" marks a requirement. "Should" marks a recommendation. "Can" marks an option.
- Distances are in meters. Angles are in degrees, unless the text says radians.

---

## 1. Introduction to R4nkine

R4nkine is a 3D rendering library. It is written in C++17. The library has the same parts as IRIS Performer. It has a scene graph, loaders, a renderer, a 2D raster library and a user interface library.

R4nkine also has a viewer, named r4fly. You use r4fly to open and inspect models. You can also use r4fly to test the features of the library.

The library has one graphics backend. The backend uses OpenGL 3.3. The backend is in the namespace `r4::gpu`. You can write a backend for another graphics API.

### 1.1 Purpose

Use R4nkine to draw a scene in real time. A scene can have many models, many textures and many moving parts. R4nkine has these functions:

- It reads model files from many formats.
- It organizes the models in a scene graph.
- It culls the parts that the camera does not show.
- It draws the scene with a GPU.
- It draws pixels on the CPU when a program needs an old style of image.

### 1.2 Related documents

Other documents explain the design and the use of R4nkine in a game:

- [DESIGN.md](DESIGN.md) explains the design decisions.
- [GAME_INTEGRATION.md](GAME_INTEGRATION.md) explains how libRealSpace uses R4nkine.
- [AUDIO.md](AUDIO.md) explains the audio part of the game.
- [CODING_RULES.md](CODING_RULES.md) lists the rules for the code.

---

## 2. System architecture

This chapter describes how the parts of R4nkine work together. Each part has one task. A part uses only the parts below it.

### 2.1 Layers

The library has layers. The lowest layer does the math. The highest layer is the program that uses the library.

```mermaid
flowchart TB
    subgraph Apps["Programs"]
        R4FLY["r4fly, the viewer"]
        EX["examples"]
        LRS["libRealSpace, the game"]
    end
    subgraph Lib["R4nkine library"]
        UI["r4::ui<br/>panels and widgets"]
        RASTER["r4::raster<br/>drawing on the CPU"]
        XR["r4::xr<br/>OpenXR"]
        RENDER["r4::render<br/>Renderer, Overlay, PostProcess"]
        SCENE["r4::scene<br/>scene graph"]
        ASSETS["r4::assets<br/>loaders and Model"]
        GPU["r4::gpu<br/>Device interface"]
        MATH["r4::Vec3, r4::Mat4<br/>r4::axes"]
    end
    subgraph Backends["Backends and third-party code"]
        GL["OpenGL 3.3 backend"]
        LIBS["glm, stb, cgltf, Assimp"]
    end
    R4FLY --> UI
    R4FLY --> RENDER
    EX --> UI
    EX --> RASTER
    LRS --> RENDER
    LRS --> SCENE
    UI --> GPU
    RASTER --> RENDER
    XR --> RENDER
    RENDER --> SCENE
    RENDER --> ASSETS
    RENDER --> GPU
    SCENE --> MATH
    ASSETS --> MATH
    GPU --> GL
    ASSETS --> LIBS
```

The assets layer reads files. It does not use the GPU. The scene layer organizes nodes. It does not use the GPU. The GPU layer is the only layer that calls the graphics API.

### 2.2 Frame flow

The program draws one frame in steps. The renderer does most of the steps in the function `Renderer::render`.

```mermaid
flowchart LR
    A["APP<br/>callbacks update nodes"] --> B["CULL<br/>frustum and LOD"]
    B --> C["Sort<br/>by state"]
    C --> D["Shadow pass<br/>optional"]
    D --> E["DRAW<br/>opaque, then transparent"]
    E --> F["Post process<br/>optional"]
    F --> G["UI and overlays"]
```

The steps are:

1. The program runs the APP traversal. The callbacks change the nodes.
2. The program calls `Renderer::render`.
3. The renderer culls the graph for the camera.
4. The renderer sorts the draw items. Opaque items are sorted by state. Transparent items are sorted from back to front.
5. The renderer draws the shadow map. This step runs only when shadows are on.
6. The renderer draws the opaque items. Then it draws the transparent items.
7. The program applies the post process. Then it draws the user interface.

### 2.3 Namespaces

All parts of the library are in the namespace `r4`. Each part has its own namespace.

| Namespace | Main types |
| --- | --- |
| `r4` | `Vec3`, `Mat4`, `translate` |
| `r4::axes` | Axis vectors and conversions of the axes |
| `r4::assets` | `Model`, `Mesh`, `Material`, `Image`, `loadModel` |
| `r4::scene` | `Node`, `Group`, `Geode`, `Switch`, `LOD`, `Billboard`, `Instancer`, `Trigger` |
| `r4::render` | `Renderer`, `Camera`, `Environment`, `RenderOptions`, `Overlay`, `PostProcess`, `Viewer`, `ViewerSDL`, `Orbit` |
| `r4::gpu` | `Device`, `createGLDevice` |
| `r4::raster` | `Surface`, `Palette`, `Font` |
| `r4::ui` | `Context`, `Input`, `Rect` |
| `r4::xr` | `Session`, `Settings` |

### 2.4 Axes and units

R4nkine uses the axes of IRIS Performer and OpenFlight:

- X points to the right.
- Y points forward.
- Z points up.
- The unit of length is the meter.

Some file formats use Y-up axes. These formats are OBJ, glTF and OpenXR. The loaders turn the root of these models one time. Use `r4::axes::fromYUpMatrix()` to turn your own data.

```cpp
#include "r4/axes.h"

r4::Vec3 zUp = r4::axes::fromYUp({1, 2, 3}); // {1, -3, 2}
float height = r4::axes::heightOf(zUp);
```

---

## 3. Getting started

This chapter shows how to build R4nkine. It also shows a small program.

### 3.1 Requirements

Use vcpkg in manifest mode. The file `vcpkg.json` lists the dependencies. These dependencies are used:

| Dependency | Use | Feature |
| --- | --- | --- |
| glm | Vectors and matrices | Always used |
| stb | PNG, JPEG, BMP, TGA and GIF images | Always used |
| cgltf | glTF 2.0 files | Always used |
| SDL2 | The viewer and the examples | `viewer` |
| Assimp | Other model formats | `assimp` |
| OpenXR loader | Virtual reality | `xr` |

### 3.2 Build

Set the variable `VCPKG_ROOT` to the folder of vcpkg. Then run these commands:

```
cmake --preset linux
cmake --build --preset linux
ctest --preset linux
```

The viewer `r4fly` is in the folder `out/build/linux/`.

To build only the library, turn off the applications:

```
cmake --preset linux -DR4_BUILD_APPS=OFF
```

### 3.3 Your first program

This program shows one model in a window. It uses SDL2 for the window. The file `examples/hello_model.cpp` has the full program.

```cpp
#include "r4/assets/model.h"
#include "r4/render/renderer.h"

std::string error;
auto device = r4::gpu::createGLDevice(SDL_GL_GetProcAddress, &error);
r4::render::Renderer renderer(*device);

auto model = r4::assets::loadModel("cow.obj", &error);
auto root = r4::scene::make<r4::scene::Group>();
root->addChild(renderer.upload(*model));

r4::render::Camera camera;
camera.lookAt({0, -5, 2}, {0, 0, 0});
camera.perspective(45, 16.0f / 9, 0.1f, 100);
renderer.render(*root, camera, 0, 0, width, height);
```

The program does these steps:

1. It creates a GPU device for the OpenGL context of the window.
2. It creates a renderer for the device.
3. It loads a model from a file.
4. It uploads the model. The upload returns a node. The program adds the node to the graph.
5. It sets the camera.
6. It renders the graph into the viewport.

---

## 4. The scene graph

The scene graph is the main structure of R4nkine. It is a set of nodes. Each node has a parent and children. The parent places its children in its own space.

This chapter describes the node types and the rules of the graph. Then it describes each special node.

### 4.1 Nodes and the graph

Each node has a type. The type decides how the renderer uses the node.

```mermaid
classDiagram
    class Node {
        +matrix()
        +addChild()
        +bounds()
        +setMask()
        +setAppCallbacks()
    }
    class Group
    class Geode {
        +addDrawable()
    }
    class Switch {
        +setValue()
    }
    class LOD {
        +setRanges()
    }
    class Billboard {
        +setMode()
    }
    class Instancer {
        +addLevel()
        +addInstance()
        +setStatic()
    }
    class Trigger {
        +setSphere()
        +setBox()
    }
    Node <|-- Group
    Node <|-- Geode
    Node <|-- Switch
    Node <|-- LOD
    Node <|-- Instancer
    Node <|-- Trigger
    Geode <|-- Billboard
```

| Node | Type | Purpose |
| --- | --- | --- |
| `Group` | `NodeType::GROUP` | Holds children. |
| `Geode` | `NodeType::GEODE` | Holds drawables. A drawable is a mesh with a material. |
| `Switch` | `NodeType::SWITCH` | Draws one child, all children or no child. |
| `LOD` | `NodeType::LOD` | Draws one child for each distance from the eye. |
| `Billboard` | `NodeType::BILLBOARD` | Turns to face the eye. |
| `Instancer` | `NodeType::INSTANCER` | Draws many copies of the same geometry. |
| `Trigger` | `NodeType::TRIGGER` | Sends events when a tracked point enters or leaves a volume. It is not drawn. |

Create a node with `r4::scene::make`:

```cpp
auto base = r4::scene::make<r4::scene::Group>();
base->setName("base");
```

A node can have only one parent in your program. Do not add a node to itself, directly or through its children. The graph must not have cycles.

### 4.2 Hierarchy and transformations

Use `addChild` and `removeChild` to change the hierarchy:

```cpp
parent->addChild(child);
parent->removeChild(child.get());
```

The matrix of a node places the node in its parent. The world matrix is the product of the matrices from the root to the node. The program sets a matrix with `setMatrix`.

```cpp
r4::Mat4 world = plane->matrix() * pylon->matrix() * missile->matrix();
```

Use `r4::translate` to make a translation matrix. This matrix moves a node by a vector.

```cpp
gear->setMatrix(r4::translate({0, 0, -1.5f}));
```

### 4.3 Groups and geodes

A `Group` holds children only. It does not draw anything. Use a group to organize the graph.

A `Geode` holds drawables. Each drawable has a mesh and a material. The renderer draws the drawables of each geode.

```cpp
auto geode = r4::scene::make<r4::scene::Geode>();
geode->addDrawable({mesh, material});
geode->clearDrawables();
```

The renderer does not draw groups. It draws the geodes below the groups.

### 4.4 Switches

A `Switch` shows one child at a time. The value of the switch is the index of the child. Two special values have a meaning:

- `Switch::kAll` shows all children.
- `Switch::kNone` shows no child.

Use a switch for parts that change state. A landing gear is an example.

```cpp
auto gear = r4::scene::make<r4::scene::Switch>();
gear->addChild(gearUp);
gear->addChild(gearDown);
gear->setValue(1);                         // shows gearDown
gear->setValue(r4::scene::Switch::kNone);  // shows no child
```

### 4.5 Level of detail

A `LOD` node chooses one child for each distance from the eye. A detailed child is for near objects. A basic child is for far objects.

The `LOD` has one range more than it has children. The ranges are the limits of the distances. The first range starts at zero.

```cpp
auto lod = r4::scene::make<r4::scene::LOD>();
lod->addChild(detailed);  // from 0 m to 150 m
lod->addChild(simple);    // from 150 m to 2000 m
lod->setRanges({0, 150, 2000});
```

The distance is measured to the center of the bounds of the node. To use another center, call `setCenter`. The option `lodScale` in the render options multiplies all distances. Chapter 6 describes the option.

### 4.6 Billboards

A `Billboard` turns its geometry to face the eye. Use a billboard for objects that are flat and must face the viewer. Trees, signs and smoke are examples.

The mode of the billboard sets the axis of the turn. Use `Billboard::Mode::Axis` when the object must stay upright. Use `Billboard::Mode::Point` when the object must face the eye in all directions.

```cpp
auto tree = r4::scene::make<r4::scene::Billboard>();
tree->setMode(r4::scene::Billboard::Mode::Axis);
tree->addDrawable({mesh, material});
```

### 4.7 Instancers

An `Instancer` draws the same geometry at many places. Use an instancer for a forest or a village. An instancer draws many copies with few draw calls.

An instancer has levels. Each level has a maximum distance. The first level is the nearest. The last level is the farthest.

```cpp
auto tree = renderer.upload(*r4::assets::loadModel("tree.glb"));
auto card = renderer.upload(*r4::assets::loadModel("tree_card.obj"));

auto forest = r4::scene::make<r4::scene::Instancer>();
forest->addLevel(r4::scene::collectParts(*tree), 150);   // up to 150 m
forest->addLevel(r4::scene::collectParts(*card), 2000);  // up to 2000 m

for (const r4::Mat4 &m : matrices) {
    forest->addInstance(m);
}
root->addChild(forest);
```

An instancer has two ways to place its copies:

- Matrices. The method `addInstance` takes one full matrix for each copy. Use this way for a few objects.
- Placements. The method `setPlacements` takes a list of `Placement` values. A placement has a position, a heading, a scale and a vertical scale. The heading is in radians. A placement uses 24 bytes. A matrix uses 64 bytes. Use placements for many objects on the ground.

```cpp
forest->setPlacements({
    {{100, 200, 0}, 0.5f, 1.0f, 1.0f},
});
```

When the placements do not change, call `setStatic`. The renderer then sends the placements to the GPU one time. The value in the call is the distance from which the instancer draws fewer copies.

```cpp
forest->setStatic(500);  // draws fewer copies beyond 500 m
```

### 4.8 Masks

A mask is a set of bits. Each node has a mask. Each camera has a mask. The renderer skips a node when the mask of the node and the mask of the camera have no bit in common.

```cpp
hidden->setMask(0);            // the node is never drawn
cloud->setMask(LAYER_CLOUDS);  // drawn by the cameras with this bit
```

Use masks to choose what each camera sees. For example, a cockpit camera does not draw the outside objects. The renderer uses the same rule for the shadow map. The render option `shadowMask` selects the casters.

### 4.9 Bounding volumes

Each node has a bounding sphere. Call `bounds()` to get the sphere. The sphere is in the space of the node. The sphere covers the node and all its children.

```cpp
const r4::Sphere &s = node->bounds();
```

The renderer uses the bounds for culling. It uses the bounds for the level of detail. The library computes the bounds again when the graph changes. The program does not need to call an update function.

---

## 5. Traversals and callbacks

A traversal walks through the scene graph. Each traversal does one task. Performer has four traversals. R4nkine has the four traversals.

| Traversal | Who starts it | Task | Status |
| --- | --- | --- | --- |
| APP | The program, one time for each simulation step | Runs the callbacks. Sets positions. Checks triggers. | Available |
| CULL | The renderer, for each camera | Finds the nodes that a camera shows. | Available |
| DRAW | The renderer | Draws the nodes. | Available |
| ISECT | A query of the program | Finds the intersections of segments and rays. | Available |

### 5.1 The application traversal

The application traversal, named APP, runs the callbacks. A callback is a function that changes a node. The program uses callbacks to move parts of the scene. The callbacks run before the frame is drawn.

Each node has two callbacks:

- The callback `before` runs before the children of the node.
- The callback `after` runs after the children of the node.

Set the callbacks with `setAppCallbacks`. Call `r4::scene::app` to run the traversal.

A callback is any function of a node. Use a class with an `operator()`: the class keeps the data that the callback needs, and the graph calls the object as a function.

```cpp
// the APP callback of the plane: its node follows the simulation
struct PlaneStep {
    Simulation *simulation;
    void operator()(r4::scene::Node &node) const {
        simulation->stepPlane();
        node.setMatrix(simulation->planeMatrix());
    }
};

auto plane = r4::scene::make<r4::scene::Group>();
plane->setAppCallbacks(PlaneStep{&simulation});

r4::scene::app(*root);
renderer.render(*root, camera, 0, 0, width, height);
```

The APP mask selects the nodes that run their callbacks. A node is skipped when the bit of the APP mask is not in the mask of the node. The callbacks of a skipped node do not run. The children of a skipped node are skipped too.

```cpp
decor->setAppMask(0);  // the callbacks of decor do not run
```

The APP traversal does not use the mask of the camera. A node that the renderer does not draw can still change in the APP traversal.

#### The fixed time step

A simulation (physics, vehicles) must give the same result at all frame rates. Thus, it uses steps of a fixed length, not the time of the frame. `r4::scene::FixedStep` (`r4/scene/fixed_step.h`) adds the time of each frame to an accumulator. `advance` gives the number of whole steps to run. The time less than a step waits for the next frame.

```cpp
r4::scene::FixedStep fixedStep(1 / 120.0f); // 120 steps a second, 8 steps a frame at most

while (running) {
    const int steps = fixedStep.advance(frameSeconds);
    for (int i = 0; i < steps; i++) {
        r4::scene::app(*root); // one step of the simulation: the callbacks
    }
    renderer.render(*root, camera, 0, 0, width, height); // CULL and DRAW
}
```

At 60 frames a second, there are two steps in each frame. When a frame is slow, `advance` gives 8 steps at most and drops the time that is late. The simulation then goes slower. It does not try to catch up, because more steps would make the next frames slower too. `alpha()` gives the part of a step that waits, from 0 to 1. Use it to draw a position between the last two steps.

The example `drive` uses this structure. Each car has an APP callback that runs one step of its physics. The group of the cars has an `after` callback that pushes apart the cars that touch. The decor has an APP mask of 0, so the traversal does not go into it.

### 5.2 Culling and drawing

The renderer does the CULL and DRAW traversals. The program does not call these traversals. The renderer runs them in `Renderer::render`.

The CULL traversal does these checks for each node:

1. It skips a node when the mask of the node does not match the mask of the camera.
2. It skips a node when its bounds are outside the view frustum.
3. It chooses one child of a `Switch`, a `LOD` or an instancer level.
4. It adds the drawables of the visible geodes to the draw list.

The DRAW traversal draws the items of the draw list. It uses the sort order that the renderer chose.

Use the render options to change the culling:

```cpp
auto &options = renderer.options();
options.frustumCulling = false;  // draw everything
options.freezeCulling = true;    // keep the view of this moment
```

When `freezeCulling` is on, the renderer keeps the eye and the frustum of the frame when the option was set. You can move the camera. The camera then shows what the renderer culled. This method helps you check the culling.

### 5.3 The intersection traversal

The intersection traversal, named ISECT, finds the intersections of segments and rays with the graph. Performer uses this traversal to test for collisions and for the ground height.

The functions are in `r4/scene/isect.h`:

- `intersect(root, segment, hit, mask)` gives the nearest hit. It returns false when the segment hits nothing.
- `intersectAll(root, segment, mask)` gives all the hits, from the nearest. When a segment goes through an edge, the two triangles of the edge give one hit.
- `ray(origin, direction, length)` makes a segment from a ray.

A `Hit` has these fields:

| Field | Value |
| --- | --- |
| `point` | The point of the hit. |
| `normal` | The normal of the face, a unit vector. It points to the start of the segment. |
| `front` | True when the segment hits the front of the face (the side where the vertices are counterclockwise). |
| `distance` | The distance from the start of the segment. |
| `node` | The Geode or the Instancer that has the triangle. |
| `matrix` | The matrix from the space of the mesh to the space of the query. |
| `drawable` | The index of the drawable in the Geode, or of the part of the Instancer. |
| `instance` | For an Instancer: the index of the instance. The matrices come first, then the placements. Else -1. |
| `triangle` | The index of the triangle in the mesh. |

The results are in the space of the parent of `root`: the query uses the matrix of `root`.

The query uses these rules:

- `faces`, the last argument: `Faces::ALL` (the default) hits the faces from the two sides. `Faces::SHOWN` hits only the faces that the renderer draws: it skips the back of a face when its material is not `doubleSided`. Use `SHOWN` for a click on what the user sees, for example not the near side of a sky dome seen from outside. Use `ALL` for the ground and the walls.
- It skips a node and its children when `(node.isectMask() & mask) == 0`. The ISECT mask is not the mask of the camera. Thus, a cloud can be shown but not hit (ISECT mask 0). A collision hull can be hit but not shown (camera mask 0).
- A Switch: the query uses only the active children.
- A LOD: the query uses only the first child, the most detailed one. The result does not change with the eye.
- An Instancer: the query uses the first level. The cells of the placements skip the placements that the segment does not cross.
- A Billboard and its children: the query skips them. A billboard turns to the eye, and a query has no eye.
- The bounds of the nodes skip the parts of the graph that the segment does not cross.

The triangles: the renderer keeps a copy of the triangles of each mesh that it uploads (`GpuMesh::triangles`). The query uses this copy on the CPU. A mesh of lines or points has no triangles. To save memory, set `RenderOptions::isectTriangles` to false before you upload the meshes that the queries do not use. At the first query of a mesh, R4nkine makes a bounding volume hierarchy of its triangles. A program without a renderer (a server) can make a `GpuMesh` with only its triangles (`TriangleSet`) and its bounds. The renderer does not draw a mesh without indices.

```cpp
r4::scene::Hit hit;
if (r4::scene::intersect(*root, r4::scene::ray(eye, forward, 100), hit, kPickMask)) {
    select(hit.node);
}
```

The example `pick` uses these queries. The example `drive` uses them for a car: a ray down for the suspension of each wheel, and segments around the body for the walls, 1440 queries a second.

The bit `assets::ISECT_SOLID` (1) marks what stops a body: the ground and the walls. A node of the model has an `isectMask`, which `Renderer::upload` gives to its scene node. An OpenFlight object with the comment `*PF NO_COLL` (decor that a vehicle goes through: buildings away from the road, trees, lamps) has not this bit, so a query with the mask `ISECT_SOLID` skips it. The ground height of the game does not use them yet (refer to [GAME_INTEGRATION.md](GAME_INTEGRATION.md)).

### 5.4 Trigger volumes

A `Trigger` is a node with a volume. The volume can be a sphere, a cylinder or a box. The volume is in the space of the trigger. Z points up.

A tracker is a point with an identifier. The program gives the trackers to the function `checkTriggers`. The function calls `onEnter` when a tracker enters a volume. It calls `onLeave` when a tracker leaves a volume.

```cpp
auto area = r4::scene::make<r4::scene::Trigger>();
area->setSphere(5000);
area->setMatrix(r4::translate({12000, 4000, 0}));
area->onEnter = [](uint32_t id) { startMission(id); };
area->onLeave = [](uint32_t id) { stopMission(id); };
root->addChild(area);

std::vector<r4::scene::Tracker> trackers = {{playerId, playerPosition}};
r4::scene::checkTriggers(*root, trackers);
```

Call `checkTriggers` in the APP step. The events depend on the positions of the trackers, not on the frame rate.

---

## 6. Frame rate and level of detail

A program must draw each frame in a fixed time. This chapter describes the tools that help you control the frame time. These tools are culling, level of detail, instancing and the statistics.

### 6.1 Why the frame time changes

The frame time depends on the number of items that the GPU draws. Each draw call has a cost on the CPU. Each triangle has a cost on the GPU. A scene with many small objects has many draw calls. A scene with a large object close to the eye has many triangles.

The tools in this chapter reduce both costs. They do not change the look of the scene when they are set well.

### 6.2 Culling

Culling removes the objects that the camera does not show. The renderer culls the nodes outside the frustum. The renderer also culls the instances of an instancer that are outside the frustum.

Culling is on by default. Turn it off only to test a scene. Turn it on again before you measure the frame time.

### 6.3 Level of detail

The level of detail gives a model with fewer details for a far object. Use a `LOD` node for one object. Use the levels of an `Instancer` for many objects.

The render option `lodScale` changes all distances at the same time. A value above 1 uses the detailed models for longer. A value below 1 uses the models with fewer details sooner.

```cpp
renderer.options().lodScale = 0.5f;  // switch to the simple models at half the distance
```

### 6.4 Statistics

The renderer counts the work of each frame. The method `stats` returns the counters of the last frame. Use the counters to find the cause of a slow frame.

```cpp
const auto &stats = renderer.stats();
printf("nodes visited: %u, culled: %u\n", stats.nodesVisited, stats.nodesCulled);
printf("opaque items: %u, transparent items: %u\n", stats.opaqueItems, stats.transparentItems);
printf("cull: %.2f ms, draw: %.2f ms\n", stats.cullMs, stats.drawMs);
```

The times are CPU times, in milliseconds. The field `gpu` has the counters of the GPU.

---

## 7. Loaders and assets

A loader reads a file. The loader makes an `assets::Model`. The model is a description of the file. It does not use the GPU. The renderer uploads the model to the GPU later.

This chapter describes the model, the loaders and the search paths.

### 7.1 The model

A `Model` has four parts:

```mermaid
flowchart LR
    F["File"] --> L["loadModel"]
    L --> M["assets::Model"]
    M --> N["nodes: a tree"]
    M --> MS["meshes: vertices and indices"]
    M --> MT["materials"]
    M --> I["images"]
    M --> U["Renderer::upload"]
    U --> S["scene::Node tree<br/>with GPU meshes and materials"]
```

- The nodes form a tree. The first node is the root.
- The meshes hold the vertices and the indices. All meshes use the same vertex format.
- The materials hold the colors, the shading and the alpha mode.
- The images hold the textures.

Each node refers to meshes by index. Each mesh refers to a material by index. The index is `-1` when the mesh has no material.

A model can also have routes and views. Only the OpenFlight loader fills them (section 7.3):

- `routes`: the paths of the vehicles and of the eye. A `Route` has a name, its points (`RoutePoint`: the position, the speed in meters a second, the pitch and the roll in degrees), the node of the route and its matrix in the model (`toModel`), the node of its vehicle (`vehicle`, `-1` if none), three flags: `host` (a path of the eye), `start` (the path at the start) and `closed` (the path loops), and `smoothTime` (the delay of the eye in the turns, in seconds). A point also has `wait`: the seconds of a stop there.
- `views`: the views saved in the file. A `View` has a name, the eye, the heading, the pitch and the field of view.

### 7.2 Loading a model

Call `loadModel`. The function chooses the loader from the extension of the file. The function returns a shared pointer to the model.

```cpp
std::string error;
auto model = r4::assets::loadModel("town/house.flt", &error);
if (!model) {
    std::cerr << error << "\n";
}
```

When the file cannot be read, the function returns `nullptr`. The function sets `error` to the reason. To list the extensions that the library reads, call `r4::assets::modelExtensions()`.

### 7.3 Supported formats

R4nkine has loaders for these formats:

| Format | Extensions | Loader |
| --- | --- | --- |
| Wavefront OBJ with MTL | `.obj` | `loadOBJ` |
| libgobj, from the SGI flight simulator | `.d` | `loadGObj` |
| YAODL, from powerflip and flip | `.ydl`, `.defs` | `loadYAODL` |
| flip objects | `.bin` | `loadFlipBin` |
| IRIS Performer, versions 1, 2 and 18 | `.pfb` | `loadPFB` |
| Designer's Workbench | `.dwb` | `loadDWB` |
| OpenFlight, versions 11, 12 and 14.2 | `.flt` | `loadFLT` |
| Compressed OpenFlight of the SGI demos | `.cflt` | `loadFLT` |
| SuperViewer of SGI | `.sv` | `loadSV` |
| Open Inventor | `.iv` | `loadInventor` |
| Softimage 3D, binary | `.hrc` | `loadHRC` |
| Line drawings | `.gset` | `loadGSet` |
| glTF 2.0 | `.gltf`, `.glb` | `loadGLTF` |
| Aircraft files of the SGI flight demos | `.ad` | `loadAircraft` |
| Config files of perfly (a scene) | `.perfly` | `loadPerfly` |

Other formats use Assimp. Build with the option `R4_WITH_ASSIMP` to read them. Examples are FBX, COLLADA, 3DS, PLY and STL.

A config file of perfly (`.perfly`) is a scene. It has one command on each line; `#` starts a comment, and a name with spaces is in quotes. `loadPerfly` reads these commands:

| Command | In the model |
| --- | --- |
| `cmdline model` | A model of the scene. The models are at the root, as perfly loads them. Their units are the units of the positions. |
| `cmdline -p x,y,z -e h,p,r` | The view of the start (`View::start`): its position, its heading and its pitch |
| `cmdline -d` | The view of the start is on the ground (`View::walk`); `-f`: it flies |
| `cmdline -F dirs` | Search paths, from the folder of the config (`.` is that folder). `loadPerfly` adds them to the search paths. |
| `loc "Name" x y z h p r` | A place of the menu Reposition of perfly: a view (`Model::views`) |
| `vehicle "Name" model path [x y z [h p r [scale]]]` | A model that moves on a path of perfly without end: a route (`Model::routes`) with the speed of its path (`Route::pathSpeed`, `Route::acceleration`). The numbers put the model in the standard orientation of a vehicle of perfly (X forward, Z up). |
| `tetherview "Name" [x y z [h p r]]` | A view tied to a vehicle (`Model::tethers`): the eye at x y z in the frame of the vehicle (Y forward, Z up), turned by h p r from the way it goes |

The other options of `cmdline` (`-E`, `-l`, `-g`, `-N`, `-L`...) are read and not used. A path with a speed below 0 (`speed -5 1000`) goes backward, the vehicle turned to the way it goes. `loadPerflyPath` and `parsePerflyPath` read a path of perfly (`.path`); `render::CameraPath::load` uses them.

An aircraft file of the SGI flight demos (`.ad`) is a model. It has one command on each line. Its positions are in the units of the model, in the frame of the model: X forward, Y right, Z down. `loadAircraft` reads these commands:

| Command | In the model |
| --- | --- |
| `MODELFILE f14/f14.flt` | The model, from the folder of the file or on the search paths |
| `SWING node x y z ...` | A wing: the DOF node `node` is modeled about its joint; the loader moves it to x y z |
| `PITCHROLL node x y z ...` | An elevator: the same |
| `WHEEL node x y z ...` | A leg of the gear: the same |
| `HARDPOINT x y z KIND model` | A store (`LRMISSILE missiles/phoenix.flt`): the model at x y z under the root of the aircraft |

The loader turns the model from Z down to Z up. The parts stay at rest: the loader does not use the numbers after the joint (the limits of the parts). The other commands (`DATA`, `WINGTIP`, `ENGINE`) are read and not used. If a store model is not found, the loader prints a message and gives the aircraft without it.

`appendModel` copies a model under a node of another model. The two loaders use it.

An OBJ file without a `.mtl` can name its materials with these conventions. A `.mtl` always has priority.

- `usemtl rgb_RRGGBB`: the color RRGGBB (hexadecimal).
- `usemtl glass`: a tinted glass, blended.
- Another name: grey.
- `g lod0`, `g lod1`...: the levels of detail of a LOD node, the first one the nearest. A level is used up to 30, 60, 90... times the radius of the object; the last one has no limit.

The airframes of the module enhanced of libRealSpace use these conventions.

An OpenFlight file can refer to other files. The loader finds these files with the search paths. Chapter 7.5 describes the search paths.

A Designer's Workbench file (`.dwb`) of the F-18 demo gives a packed color for each polygon. An older file (`pitts.dwb`, 1993) gives an index in its color table: the color times 128 plus an intensity from 0 to 127. Its header has the up axis at a different place. The loader reads the two versions.

In OpenGL 1 (`GL_MODULATE`), the texture multiplies the whole lit color, the emission too. A modern material (glTF) adds the emission after the texture. The loaders of the old formats (Performer, OpenFlight, Designer's Workbench, libgobj) set `Material::textureModulatesEmission`, so that an emissive textured face shows its picture fully lit: the street lamps of the town of perfly (an emission of 0.99, a texture of a lamp) are not white.

The sky of the old databases is a model as the others (the plane of clouds of the town of perfly, the ring of the sky of Hong Kong): lit, it is dark under the sun, and it casts its shadow on all the scene. `markSky(model)` makes its materials unlit, without shadows cast or received: a material or a texture whose name (its letters before the extension) is `sky`, `skydome`, `skybox`, `cloud` or `clouds`. r4fly calls it on each file.

The coordinates of an OpenFlight file are in the units of its header (meters, feet, inches, kilometers, nautical miles). The loader gives them in meters, as the loader of Performer: the root node of each file gets the scale. An external reference in feet in a database in meters has its true size.

The subfaces of OpenFlight are decals (`Material::decal`). A subface of a subface has a higher `Material::decalLevel`: the renderer moves each level nearer to the eye than the level under it (a polygon offset of `-level`, `-4 * level`). Thus the marks on a taxiway do not fight with the taxiway, and the taxiway does not fight with the grass. A decal does not write the depth. The renderer draws the opaque items by layer: the bases first, then the decals by their level. Two decals of the same level that overlap (two textures on one base, or a face and its copy turned the other way) do not fight: the one drawn last is seen, as with the layers of Performer. After all the opaque items, the renderer draws the opaque decals again and writes only their depth. Thus a transparent item under a decal (the foot of a lamp post under a road mark) stays hidden.

A transparent face of OpenFlight (a transparency, or a template mode that blends) is blended (`AlphaMode::BLEND`). As with the loaders of Performer, it writes the depth (`Material::blendDepthWrite`) and the texels of alpha 0 are dropped (`Material::alphaTest`). Thus a far face that is drawn after a near face does not paint over it. The buildings of Hong Kong use these faces.

A texture of OpenFlight can have a `.attr` file next to it (`road.rgb.attr`). The loader reads these values from it:

- The wrap of u and v: repeat or clamp (`Image::clampS`, `Image::clampT`).
- The point filters: a minify or magnify filter of 0 sets `Image::nearestMin` or `Image::nearestMag`. The texels are then squares.
- The magnify filters `ADD_DETAIL` (5) and `MODULATE_DETAIL` (6): the detail texture of the face (its record gives it next to the texture) becomes `Material::detailImage`. The detail is 16 times finer than the texture (`detailScale`), as the default level of SGI. It comes in when a texel of the texture covers more than 1 pixel on the screen, and it is complete at 16 pixels. `ADD_DETAIL` adds the grey of the detail minus 0.5 to the color; `MODULATE_DETAIL` multiplies the color by 2 x the grey (`detailModulate`). The sea of Hong Kong uses it.
- The environment `BLEND`: it sets `Material::textureBlend`. The grey of the texture takes the color of the face to white, and the alpha of the texture multiplies the alpha. The sky of the SGI demos uses it. Other environments multiply the color by the texture.

A `.cflt` file is an OpenFlight file whose file names are compressed by their beginning. A name that starts with n slashes (n of 2 or more) is in the folder of the database: the slashes stand for the path of the database on its machine, of n characters. In `hong_kong/hk_sgi_demo.cflt`, `////////////////////texture/road.rgb` (20 slashes for `/DATABASE/hong_kong/`) is `hong_kong/texture/road.rgb`. The folder of the database is the folder of the first file, also for the files that it refers to.

The OpenFlight loader reads the routes of the SGI demos. These routes are comments that start with `*PF`:

- On a group: `ROUTE` makes the group a route. `HOST_START` makes it the path of the eye at the start. `HOST_RT` also makes it a path of the eye. A route without a vehicle is a path of the eye too. `SMOOTH_TIME=` gives `smoothTime`.
- On a face of one vertex: `UNITS= MPH` (or `KNOTS`, `KPH`, `MPS`, `FPS`), `SPEED`, `P` (pitch), `R` (roll), `STR` (straight) and `WAIT` (a stop, in seconds). The vertex is a point of the route, not a face. A value that is not given is the value of the point before, but for `WAIT`.
- An external reference in the route group is the vehicle of the route.
- On an object: `ZONE_ABOX` or `ZONE_GBOX`, with `SWITCH_ON` or `SWITCH_OFF`, makes the object a zone (`Model::zones`), as the loader of Intersim. The object is not drawn and is not hit. Its faces give a volume in the space of its group (its parent): a box along the axes of the group (ABOX), or the planes of its faces (GBOX, or an ABOX that the matrix of the object turns). `Zone::contains` tells if a point of the space of the group is in the volume, and `Zone::toModel` goes from the space of the group to the space of the model. At each frame, before the culling, r4fly does as cperfly: with `SWITCH_ON`, the group is drawn only while the eye is in the volume; with `SWITCH_OFF`, only while the eye is out. A group that is not drawn is not hit by the queries either. A program that does not test the zones shows all the groups. Hong Kong uses them: near the terminals of the airport, the detailed terminal; away from them, a simple one.

The loader also reads the eyepoint palette (version 14.2) of the top file into `views`.

A switch of OpenFlight has masks: each mask shows a set of its children (a digit of seven segments has a mask for each figure). The loader gives them in `Node::switchMasks` (`switchWords` words for each mask, the bit i for the child i) and the mask of the file in `switchValue`. `scene::Switch::setMasks` keeps them, and the value of the switch is then a mask. A DOF of OpenFlight is a group: a program finds it by its name and moves it (the marks of the map of `drive`).

An animated group of OpenFlight (bits 1, 2 or 6 of the flags of the group: forward, swing, backward) is a sequence: a switch that shows its children one after the other. The loader gives the time of each child in `Node::seqTimes`, the swing mode in `seqSwing` and the count of the loops in `seqLoops` (0: always). The time of a child is the time of a loop divided by the count of children (version 15.8), else 1/30 s. A backward group has its children in the opposite order. `scene::Switch::setSequence` keeps these values, and the renderer sets the child shown from `Environment::time` (seconds). r4fly sets this time from its start. After its loops, a sequence shows its last child.

From version 15.1, the loader reads the color index of a face at byte 68 (32 bits), and the color index of a vertex after its packed color. The 16-bit values at bytes 20 (face) and 4 (vertex) are then the names of the colors.

A group whose name starts with `templat` is not shown: it holds the drawings that the modeler put around the model (the 747 of Hong Kong has one).

A SuperViewer file (`.sv`, the Flintstones car of the data of Performer, the X-29) is text: materials (ambient, diffuse, specular, shininess, emission) and textures (an id and an SGI image) by number, then `model NAME` ... `endmodel` blocks, each a node. In a block, these commands apply to the polygons that follow them: `material N`, `texture N`, `backface on` (the back faces are shown; without it, a polygon is seen from its front only) and `transparent 1` (the material is half transparent). A `backface` command before the first model applies to all the models. `trans_init x y z` moves the model. The polygons are `poly3dn N [textured]` (x y z, the normal, u v) or `poly3d N`. The loader cuts each polygon into triangles by ears in its plane, so the concave polygons (`concave`) are correct. The loader does not read the lights, the viewer settings and `environment_map`.

An Open Inventor file (`.iv`, ASCII or binary, versions 1.0 to 2.1) is a tree of nodes. A node changes the state for the nodes after it, and a `Separator` keeps its changes inside. DEF and USE share a node. The loader reads these nodes:

- The groups: `Separator`, `Group`, `TransformSeparator`, `Switch`, `LOD`, `LevelOfDetail` (its first child), `Array`, `MultipleCopy`, `File` (another file).
- The transforms: `Transform`, `Translation`, `Rotation`, `RotationXYZ`, `Scale`, `MatrixTransform`, `Units`. Each transform starts a node of the model.
- The engines `Rotor`, `Pendulum` and `Shuttle`: a node that moves, in `Model::animators`. `animatorMatrix(animator, seconds)` gives the matrix of its node. r4fly moves these nodes at each frame.
- The properties: `Material`, `BaseColor`, `MaterialBinding`, `NormalBinding`, `LightModel` (`BASE_COLOR` is unlit), `ShapeHints` (the vertex order, `SOLID`, the crease angle), `Complexity`, `DrawStyle` (`INVISIBLE`), `Coordinate3`, `Coordinate4`, `Normal`, `TextureCoordinate2`, `Texture2` (a file, or an image in the file), `VertexProperty` (Inventor 2.1: the vertices, normals, texture coordinates and colors of a shape, in its field `vertexProperty`), `TextureCoordinatePlane` (the texture coordinates along two directions), `TextureCoordinateEnvironment` (a sphere map), `TextureCoordinateDefault`.
- The shapes: `Cube`, `Sphere`, `Cylinder`, `Cone`, `IndexedFaceSet`, `FaceSet`, `TriangleStripSet`, `IndexedTriangleStripSet`, `QuadMesh`, `IndexedLineSet`, `LineSet`, `PointSet`, `NurbsSurface` and `NurbsCurve` (with `Coordinate3`, or `Coordinate4` for a rational NURBS). The loader cuts a NURBS surface into a grid of triangles. It reads the trimming profiles (`NurbsProfile`, `LinearProfile`), but does not apply them.

The loader skips the lights, the cameras and the text. A binary file does not give the types of its values: the loader knows the fields of the nodes above. A binary file with a node that it does not know gives an error that names the field.

The glTF loader reads glTF 2.0. A glTF 1.0 file (2015 to 2017, with the shaders and the techniques of WebGL) goes to Assimp when R4nkine has it (`R4_WITH_ASSIMP`). Without Assimp, the loader gives an error: use the glTF 2.0 version of the file.

The glTF loader changes the PBR materials to the materials of R4nkine:

- The base color gives the diffuse color. The metallic and roughness factors give `Material::metallic` and `Material::roughness`, the specular color and the shininess.
- A material with `roughness` >= 0 reflects the environment of the renderer (`Environment::envSky`, `envHorizon`, `envGround`): a sky over the horizon and a ground under it, blurred by the roughness, more at a grazing angle (Fresnel). A metal (`metallic` 1) has no diffuse light: its color is its reflection and its highlight. The other loaders give `roughness` -1: Phong only.
- The emissive texture multiplies the emissive color (`Material::emissiveImage`).
- The normal map bends the normal (`Material::normalImage`, `normalScale`). The tangent space comes from the derivatives of the position and of the texture coordinates in the fragment shader: the vertices need no tangent. `tests/data/bump.gltf` shows a mapped quad beside a real hemisphere.
- `KHR_texture_transform` of the base color texture (offset, rotation, scale) changes the texture coordinates of the mesh; without a base color texture, the one of the normal map.
- `alphaMode` gives the alpha mode: `BLEND` or `MASK` with its cutoff.
- `KHR_materials_transmission` (glass) gives a blended material: a fully transmissive material lets 85 % of the light through. There is no refraction.
- `KHR_materials_emissive_strength` multiplies the emissive color.
- `KHR_materials_unlit` gives an unlit material.
- The metallic-roughness texture multiplies the metal (blue) and the roughness (green) at each pixel. The occlusion texture (red) darkens the ambient light and the reflections, with its strength. They are read on the first texture coordinates only.
- `KHR_materials_volume` (a solid glass object) lets 55 % of the light through, not 85 %: its color shows more.
- Not read: the textures on the second texture coordinates, the clearcoat, the iridescence, the sheen, the variants (the default material is used).

### 7.4 Images

An `Image` is a set of pixels in memory. Each pixel has one byte for each channel. The first row is at the bottom of the image.

| Channels | Content |
| --- | --- |
| 1 | Grey |
| 2 | Grey and alpha |
| 3 | Red, green and blue |
| 4 | Red, green, blue and alpha |

Use `loadImage` to read an image from a file:

```cpp
r4::assets::Image image;
std::string error;
if (r4::assets::loadImage("wall.png", image, &error)) {
    int texels = image.width * image.height;
}
```

The library reads these image formats: SGI, PPM, PGM, PNG, JPEG, BMP, TGA and GIF. It also reads the scrambled 5551E images of perfly, and the Performer images `.pfi` (the textures of the `.pfb` files of Performer 2.x: RGB or RGBA, one byte for each component, the rows from the bottom).

### 7.5 Search paths

A model can refer to other files. For example, a model refers to its textures. The library searches for these files in this order:

1. The path as it is given: next to the model, and in the search paths for a relative path.
2. The ends of the path, from the longest: next to the model, in the folder above it, and in the search paths. Thus, the absolute paths of a database (`/DATABASE/hong_kong/texture/road.rgb`) are found in a copy of its folders (`hong_kong/texture/road.rgb`, next to `hong_kong/hk_sgi_demo.cflt` or next to `hong_kong/models/`).
3. The name of the file: in the folder of the model, in the folders next to it named `../textures` and `textures`, and in the search paths that the program adds.

Add a search path with `addSearchPath`:

```cpp
r4::assets::addSearchPath("C:/games/pftown");
```

Use `findAsset` to find a file in the search paths. The function returns the path of the file. When the file is not found, the function returns an empty string.

```cpp
std::string path = r4::assets::findAsset("models", "wall.rgb");
```

### 7.6 Texture upscaling

The header `r4/assets/upscale.h` enlarges small textures. The enlargement is done one time, when the texture is loaded. The library has these methods:

- `Upscale::SAI_2X`, the 2xSaI method.
- `Upscale::XBR_2X`, the xBR method with a factor of 2.
- `Upscale::XBR_4X`, the xBR method with a factor of 4.

These methods keep sharp edges in pixel art. The method treats the alpha channel as a color.

```cpp
r4::assets::Image big = r4::assets::upscale(image, r4::assets::Upscale::XBR_2X);
```

---

## 8. Rendering and the graphics state

The renderer draws the scene graph on the GPU. This chapter describes the renderer. It also describes the cameras, the environment, the options, the sorting and the shadows.

In Performer, the graphics state is a set of values that the GPU uses for a draw. In R4nkine, the graphics state is in the pipeline and in the materials. The renderer sets the state for each item.

### 8.1 The renderer

Create one renderer for each GPU device. The renderer keeps the uploaded resources.

```cpp
r4::render::Renderer renderer(*device);
```

Call `upload` to send a model to the GPU. The function returns a node. Add the node to the graph.

```cpp
auto node = renderer.upload(*model);
root->addChild(node);
```

The second argument of `upload` gets the scene node of each model node, at the same index. A program moves the vehicle of a route with `nodes[route.vehicle]`.

To upload only a part of a model, use these methods:

- `uploadMesh` uploads one mesh.
- `uploadImage` uploads one image and returns a texture handle.
- `createMaterial` creates a material from an `assets::Material`.

```cpp
auto texture = renderer.uploadImage(image);
auto material = renderer.createMaterial(assetMaterial, texture);
```

### 8.2 Cameras

A `Camera` has a position, a view matrix, a projection matrix and a mask. The methods `lookAt` and `perspective` set the matrices.

```cpp
r4::render::Camera camera;
camera.lookAt({0, -10, 5}, {0, 0, 0});    // eye, then the center
camera.perspective(60, 4.0f / 3, 0.5f, 5000);
camera.mask = LAYER_OUTSIDE;              // only nodes with this bit
```

The method `lookAt` takes the eye, the center and an optional up vector. The default up vector is Z. The method `perspective` takes the field of view in degrees, the aspect ratio, and the near and far distances.

Call `render` to draw the scene into a viewport. The viewport is in pixels. The origin is at the bottom left of the window.

### 8.3 The environment

The `Environment` sets the light, the ambient color, the background and the fog. Each renderer has one environment.

```cpp
auto &env = renderer.environment();
env.lightDirection = {-0.4f, -0.3f, -0.85f};  // the direction in which the light goes
env.clearColor = {0.1f, 0.1f, 0.2f, 1};
env.fog = true;
env.fogStart = 500;
env.fogEnd = 3000;
```

Fog gets stronger between the start distance and the end distance.

### 8.4 Render options

Use `renderer.options()` to change the render options. Each option changes one part of the rendering. The most used options are:

| Option | Default | Effect |
| --- | --- | --- |
| `clear` | `true` | Clears the target before the frame. Set it to `false` to draw over an image of the host. |
| `frustumCulling` | `true` | Removes the nodes outside the view. |
| `freezeCulling` | `false` | Keeps the culling of the moment that the option was set. |
| `sortByState` | `true` | Sorts the opaque items by state. |
| `instancing` | `true` | Groups the same items into one draw call. |
| `textures` | `true` | Uses the textures. |
| `lighting` | `true` | Lights the surfaces. Set it to `false` for flat colors. |
| `flatShading` | `false` | Uses the normal of each face. |
| `lodScale` | `1` | Multiplies the distances of the LODs and the instancers. |
| `anisotropy` | `1` | Sets the anisotropic filter for the textures that are uploaded later. |
| `shadows` | `false` | Draws the shadows of the light. Refer to section 8.6. |

To draw the scene as lines, call `renderer.setWireframe(true)`.

### 8.5 Sorting and instancing

The renderer groups the draw items. It uses the sort order to reduce the changes of state on the GPU.

- The opaque items are sorted by state.
- The transparent items are sorted from back to front. A transparent item behind another item is drawn first.

Use `sortByState = false` to keep the order of the graph. Use `instancing = false` to make one draw call for each item. These options are useful for tests. The default values are the fastest.

### 8.6 Shadows

The renderer can draw shadow maps. A shadow map is an orthographic view from the light. The shadows go up to `shadowDistance`.

```cpp
auto &options = renderer.options();
options.shadows = true;
options.shadowMapSize = 2048;
options.shadowDistance = 200;
options.shadowCascades = 1;
options.shadowMask = LAYER_TERRAIN | LAYER_ACTORS;
```

Only the nodes with a bit in common with `shadowMask` cast shadows. The option `shadowStrength` sets how dark the shadow is. The options `shadowBias` and `shadowNormalOffset` avoid the shadow acne. They are in texels of the map.

One map is sufficient for a small scene. When `shadowDistance` is large, the texels of one map are large, and the shadows near the camera are not sharp. Then use cascades:

```cpp
options.shadowDistance = 15000; // 15 km
options.shadowCascades = 4;     // the maps end at 234 m, 938 m, 3750 m and 15 km
```

Each cascade has its own map of `shadowMapSize`. The last cascade ends at `shadowDistance`. Each of the others ends `shadowCascadeRatio` (4) times nearer than the next. The renderer culls and draws the casters one time for each cascade. The maps are in one texture: with 4 cascades of 2048, its size is 4096 x 4096. If the GPU does not accept this size, the renderer decreases the size of the maps.

### 8.7 Environment and frame statistics

The renderer keeps the counters of the last frame. Chapter 6.4 shows how to read them.

---

## 9. The GPU layer

The GPU layer is the only part of the library that calls the graphics API. The other parts use the interface `gpu::Device`. This design lets you use another graphics API. The renderer, the user interface and the post process use the interface.

### 9.1 The device

Create the OpenGL device for the current context:

```cpp
std::string error;
auto device = r4::gpu::createGLDevice(SDL_GL_GetProcAddress, &error);
if (!device) {
    std::cerr << error << "\n";
}
```

The function loads the OpenGL functions at run time. The function works in a core context and in a compatibility context.

### 9.2 Handles and resources

The device uses handles. A handle is an identifier for a resource. A handle with the value 0 is empty. These handles exist:

| Handle | Resource |
| --- | --- |
| `BufferHandle` | Vertex, index and uniform data |
| `TextureHandle` | An image on the GPU |
| `ShaderHandle` | A vertex or a fragment shader |
| `PipelineHandle` | A shader, a vertex layout and the states of a draw |
| `RenderTargetHandle` | An image that a pass draws into |

Create a texture with a descriptor:

```cpp
r4::gpu::TextureDesc desc;
desc.width = 256;
desc.height = 256;
desc.format = r4::gpu::TextureFormat::RGBA8;
desc.mipmaps = true;
auto texture = device->createTexture(desc, pixels);
```

Destroy a resource when the program does not use it. For example:

```cpp
device->destroyTexture(texture);
```

The states of a draw are in the pipeline. A pipeline sets the culling, the blend mode and the depth test. Create a pipeline one time. Bind it for each draw.

### 9.3 Passes

A pass draws into a target. When the target handle is empty, the pass draws into the window.

```cpp
r4::gpu::ClearValues clear;
clear.r = 0.1f;
device->beginPass(0, 0, width, height, clear);
device->bindPipeline(pipeline);
device->drawIndexed(indexCount);
device->endPass();
```

Use `createRenderTarget` to make a target. Then use the target in a pass. Each pass must end before the next pass starts.

### 9.4 Host interoperation

A host program can draw in the same OpenGL context. R4nkine saves the state of the host before it draws. R4nkine gives the state back after it draws.

```cpp
device->beginHostInterop();
// R4nkine draws here
device->endHostInterop();
```

When R4nkine is the only user of the context, turn this function off with `setHostInterop(false)`. The caches of the device then stay valid.

---

## 10. Overlays and post process

This chapter describes two ways to change the image after the scene is drawn. An overlay draws a 2D image over the scene. A post process changes the whole frame.

### 10.1 Overlays

An `Overlay` shows a raster surface on the GPU. Use an overlay to draw a cockpit over the scene. You can also use an overlay as the texture of a mesh, for example a screen in a cockpit.

```cpp
r4::render::Overlay overlay(*device);
overlay.update(screen, &palette);
overlay.opacity = 0.9f;
overlay.draw(0, 0, width, height, width, height);
```

An indexed surface is sent as bytes. Its palette is sent as 256 colors. The shader looks up the colors. A new palette costs one small upload. A surface is sent again only when it changed.

The method `texture` returns a texture of the surface. Use the texture on a mesh.

### 10.2 Post process

A `PostProcess` changes the whole frame. The renderer draws into a target first. The post process then draws the target into the window.

```cpp
r4::render::PostProcess post(*device);
post.settings.msaa = 4;
post.settings.fxaa = true;
post.settings.quantize = true;
post.settings.palette = r4::raster::Palette::vga();

auto target = post.begin(width, height);
renderer.setTarget(target);
renderer.render(*root, camera, 0, 0, width, height);
renderer.setTarget({});
post.end(0, 0, width, height, width, height);
```

The settings change these parts of the image:

| Effect | Settings |
| --- | --- |
| Antialiasing | `msaa` (1, 2, 4 or 8) and `fxaa` |
| Big pixels | `pixelate` |
| Colors | `brightness`, `contrast`, `saturation`, `gamma`, `fade` |
| Palette | `quantize`, `palette`, `paletteSize`, `dither` |
| CRT screen | `scanlines`, `curvature`, `aberration`, `vignette` |

When no effect is on, `begin` returns an empty handle. The renderer then draws into the window.

---

## 11. The raster library

The raster library draws pixels on the CPU. Early games drew their cockpits this way. The library is in the namespace `r4::raster`. It does not use the GPU. Use an overlay to show a raster surface on the GPU.

### 11.1 Surfaces

A `raster::Surface` is an image in memory. It has one of two formats:

| Format | Pixel | Use |
| --- | --- | --- |
| `Format::INDEXED8` | 8 bits. Each value is an index in a palette. | Old games and palette effects |
| `Format::RGBA8` | 32 bits. Red, green, blue and alpha. | True colors and blending |

```cpp
r4::raster::Surface screen(320, 200, r4::raster::Format::INDEXED8);
r4::raster::Surface hud(1280, 800, r4::raster::Format::RGBA8);
```

Use `setClip` to limit the drawing to a rectangle. Use `resetClip` to remove the limit. The first row of a surface is at the top.

### 11.2 Palettes

A `Palette` has 256 colors. Use a palette with an indexed surface.

```cpp
auto palette = r4::raster::Palette::vga();
int index = palette.nearest(255, 128, 0);
```

Some methods make a new palette and keep the old one. These methods are `fadedTo`, `blendedWith`, `adjusted`, `tinted` and `rotated`. The method `rotated` moves the colors between two indices by a number of steps. Use it for water and fire effects.

```cpp
palette = palette.rotated(16, 31, 1);  // one step of the water colors
```

### 11.3 Drawing

A surface has methods for drawing. The coordinates start at the top left.

```cpp
screen.clear(r4::raster::rgba(0, 0, 0));
screen.fillRect(10, 10, 100, 40, r4::raster::rgba(255, 200, 0));
screen.line(0, 0, 319, 199, r4::raster::rgba(255, 255, 255));
screen.fillCircle(160, 100, 30, 12);
screen.blit(sprite, 40, 60, 0, 0, 0, 0, 0, &palette);
```

The method `blit` copies a surface onto another surface. A pixel with the transparent index is not copied.

### 11.4 Text

Use a font to draw text. The function `Font::builtin` gives a built-in font. It takes the size in pixels.

```cpp
const auto &font = r4::raster::Font::builtin(16);
screen.text(font, 10, 10, "ALT 1500", r4::raster::rgba(255, 255, 0));
```

---

## 12. The user interface

The user interface library draws panels and widgets. It is an immediate mode library. Each frame, the program calls the widgets again with the current values. The library does not keep the widgets between frames.

The library draws through the interface `gpu::Device`. It does not need another library for the drawing. The text uses the Liberation Sans font. This font has the SIL Open Font License.

### 12.1 The frame

Each frame has four steps:

1. Call `beginFrame` with the size of the window and the input.
2. Call the panels and the widgets.
3. Call `endFrame`.
4. Call `render` to draw the panels over the scene.

```cpp
r4::ui::Context gui(*device);

gui.beginFrame(width, height, input);
// the panels and the widgets go here
gui.endFrame();
renderer.render(*root, camera, 0, 0, width, height);
gui.render();  // over the scene
```

Call `wantsMouse` to find out if the user interface uses the mouse. Call `wantsKeyboard` to find out if a text field has the focus. When the interface uses the mouse, do not use the mouse for the scene.

### 12.2 Panels and widgets

A panel is a column of widgets. It has a title. The wheel of the mouse scrolls the panel.

```cpp
gui.beginPanel("settings", {0, 0, 260, (float)height}, "My program");
if (gui.button("Reset")) {
    reset();
}
gui.toggle("Spin", spin);
gui.slider("Speed", speed, 0, 360, "%.0f deg/s");
gui.menu("Style", style, {"Filled", "Lines"});
gui.endPanel();
```

Each widget returns a value or changes a variable. These widgets exist:

| Widget | Function | Result |
| --- | --- | --- |
| Button | `button` | Returns `true` when the user clicks it |
| Switch | `toggle` | Changes a `bool` |
| Slider | `slider` | Changes a `float` in a range |
| Menu | `menu` | Changes an index in a list |
| Radio buttons | `radio` | Changes an index in a list |
| Text field | `inputText` | Changes a `std::string` |
| Color picker | `color` | Changes a `Vec3` |
| Section | `section` | Opens or closes a group of widgets |
| Table | `table` | Shows rows of text |
| Plot | `plot` | Shows values up to a maximum |
| Tree | `treeRow` | Shows one row of a graph |
| Tree node | `treeNode`, `treePop` | Opens or closes the widgets after it, indented; the GUI keeps the state |
| Number field | `inputInt` | Changes an `int`: the buttons "-" and "+" add a step, a click on the number edits it |
| List row | `selectable` | Returns `true` when the user clicks the row |
| Label in a color | `label` with a `Color` | Shows a line of text in the color |
| Table of columns | `beginTable`, `tableRow`, `endTable` | Shows rows under headers; `tableRow` returns `true` when the user clicks the row |

Use `beginBox` and `endBox` to make an area with a frame and its own scroll bar.

### 12.2.1 Modal panel

A modal panel is at the center of the window, over a dark layer. While it is open, only its widgets use the mouse. Call `openModal` to open it. Call `beginModal` after the other panels of the frame. The cross of the panel or `closeModal` closes it.

```cpp
if (gui.button("About")) {
    gui.openModal("about");
}
// the other panels
if (gui.beginModal("about", "About", 260, 120)) {
    gui.message("R4nkine");
    if (gui.button("Close")) {
        gui.closeModal();
    }
    gui.endModal();
}
```

### 12.2.2 Menus

A bar of menus is a rectangle, for example the top of the window. Call `beginMenuBar` before the panels. In the bar, `beginMenu` is a title: a click opens its list. In a list, `beginMenu` is a submenu: it opens when the mouse is on it. `beginMenu` returns `true` when the list is open; then call `endMenu`. The lists are drawn over the panels. A click out of the lists closes them.

The menus follow the menus of the IRIX desktop: the text is italic (`Font::ITALIC`, Liberation Sans Italic), a list is one gray block in relief, and the item under the mouse and the open item are in relief.

| Function | Result |
| --- | --- |
| `menuItem(label)` | Returns `true` when the user clicks the item. The click closes the lists |
| `menuItem(label, checked)` | Shows a light at the left of the item when `checked` is `true` |
| `menuCheck(label, checked)` | Changes `checked` when the user clicks the item |
| `menuSeparator` | Shows a line between two groups of items |

```cpp
gui.beginMenuBar({0, 0, (float)width, 22});
if (gui.beginMenu("File")) {
    if (gui.beginMenu("Open")) {
        if (gui.menuItem("Mission")) {
            openMission();
        }
        gui.endMenu();
    }
    gui.menuSeparator();
    if (gui.menuItem("Exit")) {
        running = false;
    }
    gui.endMenu();
}
if (gui.beginMenu("View")) {
    gui.menuCheck("Map", showMap);
    gui.endMenu();
}
gui.endMenuBar();
```

Use `separator` to show a line between two groups of widgets in a panel.

### 12.2.3 Canvas

A canvas is a rectangle to draw in freely. In a panel, get its rectangle from `next`. The canvas is clipped to its rectangle and to the panel.

| Function | Result |
| --- | --- |
| `line`, `rect`, `circle` | Draws a line or an outline |
| `fill`, `triangle`, `fillCircle` | Draws a filled shape |
| `text` | Draws text in a color |
| `clickable` | Returns `true` when the user clicks a rectangle |
| `drag` | Returns `true` while the user drags with the left button, with the movement since the last frame |
| `wheel` | Returns the notches of the wheel when the mouse is over a rectangle |
| `mouseX`, `mouseY` | Return the position of the mouse |

Call `drag` after `clickable`: then a press on a clickable part does not start a drag. The example `ui_panel` shows a map that the mouse moves and zooms.

### 12.3 Input

The structure `Input` has the state of the mouse and the keyboard. The program fills the structure each frame.

```cpp
r4::ui::Input input;
input.mouseX = x;     // points, from the top left
input.mouseY = y;
input.left = leftDown;
input.wheel = wheel;  // notches, positive away from the user
input.text = typed;   // UTF-8 text for a text field
```

The coordinates are in points. On a screen with high density, one point has more than one pixel. Pass the scale to `beginFrame`:

```cpp
gui.beginFrame(width, height, input, 2.0f);
```

---

## 13. Navigation: the standard viewer

### 13.1 The two models of viewing

The class `r4::render::Viewer` (`r4/render/viewer.h`) is the standard viewer of R4nkine. It uses the 3D guidelines of Indigo Magic (SGI, 1996). These guidelines give two models of viewing. Do not mix them in one mode, because the same gesture moves the image in opposite directions.

| Mode | The model of the user | The view turns about |
| --- | --- | --- |
| `INSPECT` | The user holds the scene and turns it, as an object in the hand. Use it for a model or an object. | the target |
| `WALK` | The world is fixed. The user walks in it. The eye stays at `eyeHeight` above the ground, climbs the steps up to `stepHeight`, and the walls stop it. | the eye |
| `FLY` | The world is fixed. The user flies in it, through the walls. | the eye |

In the code, the camera always moves. The modes change only the point about which the view turns, and the direction of the gestures.

### 13.2 The gestures

The gestures do not depend on the device. An adapter calls them:

| Gesture | `INSPECT` | `WALK` and `FLY` |
| --- | --- | --- |
| `rotate(dx, dy)` | Turns the scene about the target (a turntable, or a free trackball when `turntable` is false). | Turns the head. |
| `pan(dx, dy)` | Moves the scene in the plane of the view. | A step to the side, and an elevator (`WALK`: no elevator). |
| `dolly(steps)` | Moves the eye to the target. | Goes forward. |
| `move(axes, run)` | Moves the eye and the target together (the held keys). | Moves the eye (the held keys). |
| `seek(ray)` | The point hit becomes the target, half as far. | Goes half of the way to the point hit, and looks at it. |
| `teleport(point)` | The point becomes the target. | The feet go to the point. |
| `turnAbout(pivot, degrees)` | Turns the view about a vertical axis through `pivot`. | Same. |

`seek` and `WALK` use ISECT queries (section 5.3) of `viewer.world`, with `viewer.isectMask`. Without `world`, `seek` does nothing and `WALK` does not follow the ground.

```cpp
r4::render::Viewer viewer;
viewer.world = root.get();
viewer.frame(root->bounds());        // INSPECT, the home view
// each frame:
viewer.update(dt);                   // the seek, the held keys, the ground of WALK
viewer.apply(camera, aspect);
```

`setMode` keeps the view. When the mode changes to `INSPECT`, the target is the point that the eye looks at. `home` goes back to the view of `frame` or `place`. `rayAt(x, y)` gives the ray from the eye through a point of the view, for a selection.

### 13.3 The mouse, the trackpad and the keyboard

The header `r4/render/viewer_sdl.h` connects SDL2 to the viewer. R4nkine does not link SDL. Include this header only in a program that uses SDL2.

```cpp
r4::render::ViewerSDL input;
// in the loop of the events:
input.handle(event, viewer, gui.wantsMouse());
// each frame:
input.setViewport(0, 0, windowWidth, windowHeight);   // in points
input.update(viewer, dt);                              // the held keys, then viewer.update
float x, y;
if (input.clicked(x, y)) { /* a selection */ }
```

The gestures are for a mouse and for a trackpad, which has no middle button. The guidelines of 1996 use a mouse with three buttons; R4nkine keeps their two models of viewing, not their gestures.

| Input | Gesture |
| --- | --- |
| Left drag | Turn |
| Shift + left drag, middle drag | Pan |
| Ctrl + left drag | Dolly |
| Right drag | `INSPECT`: pan. `WALK`, `FLY`: turn the head. |
| Wheel, two fingers | Dolly |
| Click | For the program (`clicked`) |
| Double click | Seek |

The keys: W A S D (Z Q S D on AZERTY) move, Space and C go up and down, Shift runs, the arrows turn, Home or H goes home, V selects the next mode. The pointer changes with the gesture: a hand to turn, four arrows to pan, two arrows to dolly.

`capture(true)` gives the mouse look of a game: the pointer is hidden, and the motion turns the view. A left click is then for the program, at the center of the view.

### 13.4 The VR controllers

The header `r4/xr/xr_viewer.h` (library `r4nkine_xr`) connects the VR controllers to the viewer. The headset gives the head. The viewer places the tracking space (`trackingOrigin`), and the gestures move it. `vrScale` makes the user larger or smaller than the world.

| Input | `WALK` and `FLY` | `INSPECT` |
| --- | --- | --- |
| Left stick | Moves where the head looks. The left trigger moves faster. | - |
| Right stick, left and right | A turn by steps of `snapAngle` about the head | - |
| Right stick, up and down | `FLY`: up and down | - |
| Right trigger | Held: a ray from the right hand. Released: a teleport to the point hit. | - |
| Grip of one hand | `FLY`: holds the world and moves it | Holds the world and moves it |
| Grips of the two hands | `FLY`: moves, turns and scales the world | Moves, turns and scales the world. The hands apart make the world larger. |
| B or Y | Home | Home |
| X | The next mode | The next mode |

In `INSPECT`, the user holds the scene in the hands, as in the model of the guidelines.

```cpp
r4::xr::ViewerControls controls;
// each frame, after beginFrame:
controls.update(*session, viewer, dt);
viewer.update(dt);
session->setOrigin(viewer.trackingOrigin());
```

`aiming()` and `aim()` give the ray of the teleport, so that the program can show it.

### 13.5 Paths of the eye

The class `r4::render::CameraPath` (`r4/render/camera_path.h`) reads the paths of perfly (`.path`, for example `perfly -A town.flt,tour.path,Tour`). A path is a text file with one command on each line:

| Command | Function |
| --- | --- |
| `speed V A` | The speed V in units a second, reached with the acceleration A. A speed below 0 goes backward along the path |
| `line x0 y0 z0 x1 y1 z1` | A straight line |
| `fillet R` | An arc of radius R between the line before and the line after |
| `close` | The path loops: the end goes back to the start |

`sample(s, point, direction)` gives the point and the direction at a distance along the path. `advance(s, v, dt)` moves the distance and the speed by a time step. A program puts the eye on the point with `Viewer::setEye`, and turns it to the direction with `Viewer::setAngles`.

`setWaypoints(points, closed)` makes a path from the points of a route (`Waypoint`: the position, the speed, the pitch, the roll and the wait). Each point has its speed: `advance` uses the speed at the distance, at least 1 unit a second, so that a point of speed 0 is reached. With its argument `pause`, `advance` stops on a point that has a wait for that time. `at(s)` gives a `Sample`: the point, the direction, the speed, the pitch and the roll, interpolated between the points.

### 13.6 The orbit camera

The class `r4::render::Orbit` turns a camera around a point. The user moves the view with the mouse. The orbit uses the same method as the trackball of perfly.

```cpp
r4::render::Orbit orbit;
orbit.target = {0, 0, 0};
orbit.distance = 20;
orbit.turn(dx, dy);  // degrees, from the mouse
orbit.apply(camera, 45, aspect, 0.1f, 1000);
```

The method `turn` changes the heading and the pitch. The method `pan` moves the target. The method `angles` gives the heading, the pitch and the roll in degrees. The method `setAngles` sets them.

---

## 14. Virtual reality

The header `r4/xr/xr.h` supports virtual reality with OpenXR. The renderer draws the two eyes. The headset shows the images.

```cpp
std::string error;
auto xr = r4::xr::Session::create(*device, {}, &error);
while (xr->pollEvents()) {
    if (xr->beginFrame()) {
        for (int i = 0; i < xr->eyeCount(); i++) {
            renderer.setTarget(xr->eye(i).target);
            renderer.render(*root, xr->eye(i).camera, 0, 0, xr->eye(i).width, xr->eye(i).height);
        }
        renderer.setTarget({});
    }
    xr->endFrame();
}
```

The OpenGL binding works only on Windows. On other systems, `create` returns an error. Build the virtual reality part with the option `R4_BUILD_XR`.

---

## 15. The viewer r4fly

The viewer r4fly opens models and shows them. It has panels for the camera, the lighting, the rendering and the statistics. It is the main tool for tests. Use it to check a model before you use the model in a program.

### 15.1 Start

Start r4fly with one or more files. Each file is loaded under one root. Without a file, r4fly shows an empty window.

To open other files, drop them on the window. They replace the scene. Files that you drop together make one scene. If r4fly cannot read a file, the scene stays and the left panel shows the reason. A `.path` file alone adds its tour to the scene.

On macOS, you can also use **File > Open** (Cmd + O) or the button **Open...** of the left panel. R4fly.app also opens the files from the Finder. Refer to `apps/quicklook/README.md`.

```
r4fly model.obj other.obj
r4fly -F pftown:pftexture:pfmodel pftown/town.flt
```

### 15.2 Mouse and keys

The view is the standard viewer (section 13). It starts in `INSPECT`. The panel **Camera** or the key `m` selects `WALK` or `FLY`. The world is in meters, at its true size. The first file stays where it is; the other files are put side by side on its right, without a change of scale. In `WALK` and `FLY`, the eye height (1.7 m), the speed (4 m/s) and the body are in meters, and so are the scale of virtual reality and the reach of the shadows (at most 200 m). OpenFlight files give their units, and the loader converts them to meters. glTF files are in meters. For a format without a unit (OBJ, Inventor, pfb...), `-unit M` gives the meters of one unit.

| Input | Action |
| --- | --- |
| Left button and move | Turns the view |
| Shift + left button and move, right button and move (`INSPECT`) | Moves the view |
| Right button and move (`WALK`, `FLY`) | Turns the head |
| Ctrl + left button and move, wheel, two fingers | Dolly |
| Click | Selects the node under the pointer (the faces that the renderer draws). A click in the empty space clears the selection. |
| Double click | Goes to the point (half of the way) |
| Wheel over a panel | Scrolls the panel |
| F1 | Shows or hides the user interface |
| `m` | Selects the next mode: `INSPECT`, `WALK`, `FLY` |
| `w` (`INSPECT`) | Shows the scene as lines |
| `s` (`INSPECT`) | Shows or hides the statistics |
| W A S D, Space, C, arrows (`WALK`, `FLY`) | Move, go up and down, turn. Shift runs. |
| `r`, `h` | Resets the view |
| `t` | Flies the tour (a `.path` file or a route of the file) or stops it |
| `v` | Starts or stops virtual reality |
| Escape | Quits |

In the headset, the controllers use `r4/xr/xr_viewer.h` (section 13.4). The right trigger shows a ray to the point of the teleport.

### 15.3 Command line

These options are available:

| Option | Effect |
| --- | --- |
| `-size WxH` | Sets the size of the window in pixels |
| `-F paths` | Gives the search paths. Separate the paths with `:` |
| `-post effects` | Sets the post process. For example, `-post msaa4,fxaa,crt,pixel3,ega` |
| `-wire` | Starts with the scene drawn as lines |
| `-shadows` | Starts with shadows on |
| `-scale S` | Sets the scale of the user interface |
| `-nogui` | Starts without the user interface |
| `-stats` | Shows the statistics |
| `-view` | Sets the start view |
| `-state` | Sets the state mask of the models |
| `-unit M` | Sets the meters of one unit of the files after it, for the formats without a unit (default 1) |
| `-frames N` | Stops after N frames |
| `-snap file` | Saves one frame to a file |
| `-core` | Asks for a core OpenGL context |
| `-vr` | Starts in virtual reality, when R4nkine is built with it |
| `-tour NAME` | Flies the tour NAME at the start (`r4fly -tour Host_RT hk_sgi_demo.cflt`) |
| `-board` | Puts the eye on board the vehicle of the tour, not behind it |
| `-saved N` | Shows the saved view N (from 1) at the start |
| `-tether NAME` | Ties the eye to the model NAME of the traffic at the start |
| `-tetherview NAME` | Uses the tether view NAME (`-tetherview "From Above"`) |
| `file.path` | A path of the eye of perfly over the file before it on the command line (`r4fly town.pfb tour.path`). The key `t` or the panel **Camera** flies the tour. |
| `file.perfly` | A config file of perfly (`r4fly data/town.perfly`): a scene and its demo. Refer to chapter 7.3. |
| `file.ad` | An aircraft file of the SGI flight demos (`r4fly f14.ad`): its model with its moving parts in place. Refer to chapter 7.3. |

A config file of perfly (`.perfly`) and an aircraft file (`.ad`) are models. Chapter 7.3 gives their commands. In the panel **Camera**, the menu **Tether** ties the eye to a vehicle, and the menu **Tether View** selects a tether view. Without tether views, the eye is behind the vehicle. The view of the start (`-p`, `-e`) is the first view of r4fly, in WALK with `-d`.

### 15.4 Panels

The left panel has these sections:

- **Camera** sets the mode (`INSPECT`, `WALK`, `FLY`), the field of view, the angles, the distance (`INSPECT`) or the speed and the eye height (`WALK`, `FLY`), the clip planes and the standard views. It also has the tours: the menu of the tours, **Fly** or **Stop**, the speed, the lines of the paths, the eye behind the model of the tour or on board, the traffic (the routes that are not paths of the eye: their models move on their routes), and the buttons of the views saved in the file. The group `SHADOW` of the model of a route (a flat shape under the wheels) goes on the ground under the model at each frame: a ray of ISECT finds the ground, and the shadow turns to the heading of the model.
- **Lighting** sets the light and its color, and **Emission**: it multiplies the emission of all the materials (0 none, 1 as the files give it; `Environment::emission`). The town of perfly makes its facades and the canopy of its gas station self-lit: a lower emission shows them lit by the sun.
- **Environment** sets the background and the fog.
- **Rendering** sets the lines, the textures and the state mask.
- **Culling** sets the frustum culling, the freezing of the culling and the LOD scale.
- **Optimisations** sets the sort by state, the instancing and the vertical sync.
- **Post Process** sets the effects of the frame.

At the start, the panels of the scene graph and of the statistics are hidden. The check box **Scene Graph** of the left panel shows the scene graph. The check box **Stats** shows the panel of the statistics. The panel shows the frame rate and the times of the last frames.

---

## 16. Examples

The folder `examples` has small programs. Each program shows one part of the library. The programs make their meshes in code. Some programs use a panel of the user interface.

| Example | What it shows |
| --- | --- |
| `hello_model` | The smallest program. It shows a model or a box in a window. |
| `forest` | An instancer with many trees and two levels of detail. |
| `hierarchy` | A plane and its missiles. The matrices go down the graph. A switch shows the landing gear. |
| `ui_panel` | A panel of the user interface that controls a box. |
| `cockpit` | A cockpit drawn on the CPU with `r4::raster`, over the scene. |

In the `hierarchy` example, the keys are:

- `Space` fires a missile from a pylon.
- `R` reloads the pylons.
- `G` moves the landing gear. The gear is a switch.

Build the examples with the option `R4_BUILD_EXAMPLES`. Run an example from the build folder, for example `out/build/linux/hierarchy`.

The folder `examples/common` has the window and the meshes that the examples share. This folder is not part of the library.

---

## 17. Coding rules

The coding rules are in [CODING_RULES.md](CODING_RULES.md). These rules apply to all code in R4nkine.

- Use `clang-format` for each file that you change.
- Put braces around each block.
- Write one statement on each line.
- Use an enumeration for each identifier of a set of values.
- Write few comments. Comment only functions, types and the reasons for a decision.
- Write the documentation in ASD-STE100.

---

## Appendix A: Glossary

| Term | Meaning |
| --- | --- |
| APP | The traversal that runs the callbacks of the nodes. |
| CULL | The traversal that finds the nodes that a camera shows. |
| DRAW | The traversal that draws the nodes. |
| ISECT | The traversal that finds the intersections of segments and rays (`r4/scene/isect.h`). |
| Drawable | A mesh with a material. A geode holds drawables. |
| Geode | A node that holds drawables. |
| Instancer | A node that draws many copies of the same geometry. |
| LOD | Level of detail. A node that chooses a child by distance. |
| Mask | A set of bits. A node and a camera use masks to decide if the node is drawn. |
| Pipeline | A GPU object that sets the shader and the states of a draw. |
| Placement | A position, a heading and scales for one copy in an instancer. |
| Trigger | A node with a volume. It sends events when a tracked point enters or leaves the volume. |
