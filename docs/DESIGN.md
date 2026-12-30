# R4nkine design

R4nkine is a 3D rendering library. Its model is IRIS Performer. It has these parts:

- a scene graph for high speed,
- loaders for many asset formats,
- a viewer that shows the assets.

R4nkine is in C++17 for the GPUs of today.

The name comes from the Rankine scale. The Rankine scale is the absolute version of the Fahrenheit scale. Fahrenheit was a scene graph of SGI, Microsoft and HP. They announced it in 1997, but they did not release it. R4nkine is a homage to the old OpenGL demos.

## Goals

1. **Speed**: the renderer culls, sorts by state, batches and instances. The CPU work for each object is small. There is no CPU work for each triangle.
2. **All assets**: each loader makes one neutral format (`r4::assets::Model`). Thus, a game can replace an old asset with a modern asset. The code of the game does not change.
3. **A world that changes**: you can add and remove nodes at run time (forests, villages, cities on a terrain). The bounds stay correct without manual updates.
4. **Different backends**: no code above `r4::gpu` calls a graphics API.
5. **Embedded use**: R4nkine can operate in a game that draws a part of its frame with fixed-pipeline OpenGL (libRealSpace).

## Layers

```
apps      r4fly (the viewer, after perfly), demos
ui        the panels of Performer: buttons, switches, sliders, menus, trees
raster    2D on the CPU: indexed or true-color surfaces, primitives, fonts
render    cull → shadow pass → draw list → sort → batch/instance → passes;
          materials; fog; overlays (raster surfaces), post process (MSAA,
          FXAA, CRT, palette)
scene     Node, Group, Geode, Switch, LOD, Billboard, Instancer
assets    Model, Mesh, Material, Image; loaders: OBJ/MTL, libgobj .d,
          YAODL, flip .bin, pfb, dwb, OpenFlight, gset, glTF 2.0, the
          other formats through Assimp; SGI,
          PPM, 5551E, PNG/JPEG/BMP/TGA/GIF; pixel art scalers (2xSaI, xBR)
gpu       Device: buffers, textures, shaders, pipelines, draws
          backends: OpenGL 3.3 (done), SDL3 GPU / Vulkan (not done)
core      math: glm (Vec3, Mat4, column-major), Box, Sphere, Frustum
```

The RealSpace data (Strike Commander, Tactical Operations) is not in these layers. libRealSpace reads it. Code in libRealSpace converts it into R4nkine models (r4bridge) and shows it (r4objviewer, neosc_r4). Refer to "RealSpace (libRealSpace)".

## Dependencies

The dependencies come from vcpkg in manifest mode. The manifest is `vcpkg.json`. The baseline is in `vcpkg-configuration.json`. It is the same baseline as libRealSpace.

- **glm**: vectors and matrices. `r4::Vec3` and `r4::Mat4` are `glm::vec3` and `glm::mat4`. Thus, a program that uses glm gives its values without conversion. R4nkine needs `GLM_FORCE_CTOR_INIT`: vectors are zero and matrices are identity by default. The target defines it for its users.
- **stb**: the usual image formats.
- **cgltf**: glTF 2.0.
- **Assimp** (`assimp` feature, option `R4_WITH_ASSIMP`): the other model formats (FBX, COLLADA, 3DS, LWO, PLY, STL, X, Blender and more). `loadModel` uses the loaders of R4nkine first. Assimp reads only the extensions that they do not read. The root node turns the model from Y up to Z up, as for glTF. Without Assimp, these formats are not read.
- **SDL2**: only for r4fly (the `viewer` feature).
- **OpenAL Soft**: only for `r4nkine_audio` (the `audio` feature). Its license is LGPL: link it dynamically. Refer to [AUDIO.md](AUDIO.md).
- **OpenXR loader**: only for `r4nkine_xr` (the `xr` feature, default on Windows). Refer to "Virtual reality (`r4::xr`)".

The GUI (`r4::ui`) is a part of the library. It draws through `r4::gpu`. `tools/bake_font.cpp` makes its font in `src/ui/font_data.inc`.

The library does not need a graphics header or a GL loader. It loads the OpenGL functions at run time.

## Conventions

- **Space**: the axes are right-handed and Z is up. Performer, OpenFlight, Vega, OpenSceneGraph, VulkanSceneGraph and the flight simulators use the same axes.
  - X is right, Y is forward, Z is up. The units are meters.
  - `r4/axes.h` gives the names of the axes: `axes::kRight`, `kForward`, `kUp`, `headingOf`, `pitchOf`, `heightOf`.
  - The code uses these names. It does not write `{0, 0, 1}`. Thus, the code that uses the convention is the code that includes this header.
- **One convention inside, one conversion at each border**:
  - These sources are Y-up: OBJ, glTF, the gobj and YAODL files of the SGI demos, a game with Y-up code (libRealSpace), the tracking space of OpenXR.
  - `axes::fromYUpMatrix()` turns a Y-up source one time, at the root of its data. `transformFromYUp` turns one transform.
  - No other code makes a conversion.
  - The two conventions are right-handed. Thus, the turn keeps the winding of the faces. It has no cost at run time (one matrix, or one time for each vertex when the asset loads).
- **Matrices**: column-major, `p' = M * p`. The GL backend uses the OpenGL clip space.
- **Images**: the rows start at the bottom (OpenGL order). Each channel has 8 bits.
- **Ownership**: the scene nodes are `shared_ptr`. The GPU meshes and materials are `shared_ptr`. They release their buffers when the last user releases them.

## GPU interface (`r4::gpu::Device`)

The interface uses the model of the explicit APIs (Vulkan, Metal, D3D12). Thus, all the backends can implement it.

- **Resources**: they are opaque handles: `BufferHandle`, `TextureHandle`, `ShaderHandle`, `PipelineHandle`.
- **States**: the pipelines contain the states. The program makes the pipelines before it uses them. A pipeline contains the vertex layout, the blending, the depth, the culling, the polygon mode and the polygon offset.
- **Uniforms**: they are in uniform buffers. The device binds a uniform buffer by slot and by range. The object matrices of a frame go into one buffer. Each draw binds its range.
- **Shaders**: the GL backend uses GLSL 330. GLSL 330 has no `binding` qualifier. Thus, `ShaderDesc` binds the uniform blocks and the samplers to slots by name. The other backends will use the same sources, compiled to SPIR-V and then cross-compiled.
- **Readback**: `readPixels` waits until the GPU completes the frame. `readPixelsAsync` does not wait. It starts the copy of the pass into a pixel buffer. Then it gives the last copy that the GPU completed, usually the copy of the frame before. The GL backend uses three pixel buffers and a fence for each copy.
- **GPU times**: `beginGpuTimer` and `endGpuTimer` measure the GPU time of the commands between them, in a slot. The intervals do not overlap. A slot can have many intervals in a frame. `endGpuFrame` closes the frame. `gpuTimes` gives the time of each slot in the last frame that the GPU completed. It does not wait. The GL backend uses `GL_TIME_ELAPSED` queries.
- **Host interop**: `beginHostInterop()` and `endHostInterop()` save and restore the GL state of a host that uses the same context. With these functions, R4nkine draws in libRealSpace between its fixed-pipeline passes. `setHostInterop(false)` turns them off when the host does not draw with the API (a core context where only R4nkine draws): the device keeps its caches and makes no GL query.

### OpenGL 3.3 backend

- **Function loading**: the backend loads the functions at run time through the loader of the window system (`SDL_GL_GetProcAddress`). The library does not need a GL header or a loader library.
- **One VAO for each pipeline**: OpenGL 3.3 has no separate vertex formats (they come with OpenGL 4.3). Thus, the backend sets the attributes again only when the buffers of a VAO change.
- **State cache**: the backend keeps all the states in a cache. Thus, it does not send the same state two times.
- **Profiles**: the backend operates in a core context and in a compatibility context. Above OpenGL 2.1, macOS has only core contexts (up to 4.1). Thus, r4fly requests a 4.1 core context on macOS.

## Frame sequence

1. **Cull**: the renderer goes through the graph with the world matrices.
   - It compares the bounding sphere of each node with the frustum.
   - When a node is fully inside, the renderer does not test its children.
   - When a node is outside, the renderer ignores the node and its subtree.
   - A Switch goes into its active children. A LOD goes into the child for the distance to the eye.
   - The renderer ignores a node when its mask has no bit of the camera mask.
2. **Shadow pass** (when `RenderOptions::shadows` is on):
   - The renderer cuts the view into 1 to 4 cascades (`shadowCascades`), by the distance. The last cascade ends at `shadowDistance`. Each of the others ends `shadowCascadeRatio` times nearer than the next.
   - Each cascade has a map of `shadowMapSize`: an orthographic view from the light, over the sphere around its part of the view. It takes the casters up to `shadowCasterReach` in the direction of the light. The maps are the tiles of one depth texture.
   - The size of the sphere does not change when the camera turns, and its center moves by complete texels. Thus, the shadows do not shimmer when the camera moves.
   - For each cascade, the renderer culls the graph again from the light, with the camera mask and `shadowMask`.
   - The casters are the opaque items of the materials with `castShadows`. A cascade ignores the casters that are smaller than its texel.
   - Each pixel uses the first cascade that contains it. At the end of a cascade, the pixel mixes the shadow with that of the next cascade.
   - The receivers compare their depth with a 3 x 3 PCF filter. A normal offset and a bias prevent shadow acne. They are in texels of the cascade: they stay small near the camera. The shadow fades at the end of `shadowDistance`.
   - The lit materials lose the direct light in the shadow. The unlit materials lose `shadowStrength` of their color.
3. **Draw list**: each visible drawable becomes an item. The item contains the mesh, the material, the world matrix, the depth and the pipeline.
4. **Sort**: the renderer sorts the opaque items by pipeline, then by material, then by mesh. This decreases the number of state changes. It sorts the transparent items from back to front. The items sort first by the `drawOrder` of their material (bins). A bin below 0 is a background bin: its items go before all the others, also if they are blended (the sky, the clouds of a game).
5. **Upload**: the model matrices of all the items go into one vertex buffer. The renderer uploads this buffer one time for each frame. The shader reads the matrices as a per-instance stream (locations 4 to 7). The shader calculates the normal matrix.
6. **Draw**: consecutive items with the same mesh, material and pipeline become one instanced draw. The draw starts at their offset in the matrix buffer. The device does not bind again a binding that did not change.

**Billboards**: a billboard turns about the origin of its node. Its -Y axis points to the eye. An axis billboard turns about Z only. A point billboard turns about Z and X. Its bounds are around its origin. Thus, the bounds stay correct for all the turns.

**APP traversal**: a node can have two APP callbacks. `before` runs before the traversal of the children. `after` runs when the children are done. A callback can change its node and add or remove its children. `app(root, mask)` runs the callbacks in depth first order. Each node has an APP mask, different from the mask of the camera. Thus, a node that is not drawn is still updated.

**Triggers**: a `Trigger` node is a volume: a sphere, a cylinder about the Z axis or a box, in the space of the node. It is not drawn and it has no bounds. `checkTriggers(root, trackers, mask)` is an APP traversal. It compares the positions of the trackers with the volumes below `root`. It calls `onEnter` when a tracker comes into a volume and `onLeave` when it goes out or when it is not in the list.

**Instancers**: an instancer has levels and a list of instances. Each level has parts and a maximum distance. Each part is a drawable at a matrix.
- The placements are in cells of 256 units across the up axis, each with its bounds. The renderer culls a cell first, on its distance and on the frustum. When a cell is fully in the view, the renderer does not test its instances. When a cell is fully in one level, the renderer does not select the level of its instances.
- The renderer tests an instance on a sphere from its position and its scale. It makes the matrix of the instance only when the instance is drawn.
- The visible instances of a part of a level become one item, with all their matrices. Thus, the sort and the draw do not see each instance.
- A static instancer (`setStatic`) keeps its placements in a GPU buffer, in a fixed random order. The vertex shader makes the matrix of each placement. For each frame, the renderer does no work for each placement: it selects one level for the nearest point of the instancer and draws all its placements with one call for each part. Beyond `thinFrom`, it draws only the first placements, (thinFrom / distance)² of them, and they grow to keep the cover. The placements cast shadows: the shadow pass draws the same placements, at the same level, with one call for each part and each cascade. When a material has an alpha mask or an alpha test, the shader of this pass reads the alpha of the texture. To remove these shadows, use the mask of the node and `RenderOptions::shadowMask`.

An instance is a matrix or a `Placement`. A `Placement` is a position, a heading, a scale and a vertical scale: 24 bytes instead of 64. The forests use placements. `Instancer::setUp` sets the up axis of the placements.

**Fog**: `Environment` has a linear fog (`fogStart`, `fogEnd`, `fogColor`). It applies to all the materials. The application can set the far plane just after `fogEnd`. Thus, the depth buffer keeps its precision.

**Time**: `Environment::time` gives the time in seconds. The application sets it. The animated textures use it.

**Bounds**: the renderer calculates the bounds only when it needs them. A change to a node (matrix, children, drawables) sets a flag on the node and on its ancestors. The next call to `bounds()` calculates only the nodes with the flag. Thus, you can add or remove nodes at run time without full updates.

## GUI (`r4::ui`)

The GUI looks like the GUI of IRIS Performer (libpfutil), as the perfly port in legacy_opengl_demo shows it:

- the same colors and reliefs,
- the yellow lights of the switches,
- the blue bars of the sliders,
- the lists of the menu buttons.

The model is immediate. Each frame, the program calls the widgets with its own variables. The widgets tell the changes.

The widgets for forms: `tabs` (a row of tabs over the width of the panel, in the colors of the headers of the sections; the selected tab has the color of the panel and opens on it), `select` (the label on the left, a list on the right) and `inputText` (the label on the left, a text field on the right). A click on a text field gives it the focus. The application gives the typed text (UTF-8) and the edit keys in `Input`. Enter or a click out of the field keeps the text, and Escape gives back the text from before. `wantsKeyboard()` tells the application that a text field has the focus. With the `open` argument, `beginPanel` puts a cross at the right of the title: a click on it sets `open` to false. The font draws Latin-1: the field keeps UTF-8, and its caret moves by characters.

The CPU builds a frame into one vertex buffer. The buffer contains rectangles, triangles and glyphs. They all use one texture: the font atlas and a white texel. The GPU draws the frame with one pipeline and a small number of draws. The scissor clips the draws to the panels. When the widgets of a panel are taller than the panel, the wheel and a scroll bar scroll the panel. The thumb of the bar follows the mouse, and a click on its track moves it there. `beginBox` and `endBox` put widgets in a framed area of the panel, with its own scroll and scroll bar. Just under `tabs`, the box opens on the selected tab: the tabs stay at their place, and only the page scrolls. A list of a `select` that is higher than the window keeps the height of its items and scrolls: the wheel or a scroll bar on its right. When it opens, it shows its selected item.

## Texture quality

- **Scalers**: `r4/assets/upscale.h` enlarges an image one time when it loads: 2xSaI, xBR 2x, xBR 4x. The alpha counts as a color. Thus, the clear holes keep sharp edges.
- **Mipmaps**: `Image::mipmaps` selects them for each image.
- **Anisotropic filter**: `RenderOptions::anisotropy` applies to the textures that load after the change. `Limits::maxAnisotropy` gives the maximum of the GPU.

## 2D layers and post process

`r4::raster` draws on the CPU into surfaces of all sizes. A surface is indexed (one byte for each pixel and a palette, as VGA) or true color. `r4::raster` does not use the GPU. Thus, a game can continue to draw its cockpit pixel by pixel.

`render::Overlay` shows a surface:

- The indices go to the GPU as an R8 texture.
- The palette goes to the GPU as a 256 x 1 texture.
- The shader finds the colors in the palette. The transparent index is clear.
- Thus, a palette effect costs one upload of 1 KB.
- The overlay sends a surface again only when its version changes.
- `Overlay::texture()` draws the surface into a render target, for a material.

The device has **render targets**. A render target has a color texture, a depth buffer and multisampled buffers. A blit resolves the multisampled buffers into the texture. The device also has **texture updates**.

`PostProcess` gives the render target for the frame. Then it applies the effects in one pass (two passes with FXAA). For the reduction to a palette, the CPU makes a table of 32 x 32 x 32 colors. Each entry is the nearest color of the palette, after an ordered dither.

## Render options and measurements

`Renderer::options()` sets the stages on and off at run time. Thus, you can see the effect of each stage:

- frustum culling,
- sort by state,
- merge of equal items into instanced draws,
- textures,
- lighting,
- flat shading and Gouraud shading of the palette ramps,
- a scale on the distances of the LODs and the instancers,
- shadows and their parameters,
- anisotropic filter.

**Freeze culling** keeps the frustum and the eye of that moment. Then you can move the camera out and look at the culled nodes. `stats()` gives the counters of the frame and the CPU time of each stage (cull, sort, upload, draw).

## Old formats

Each loader is a port of the loader in legacy_opengl_demo. The loaders keep the original behavior and translate it into the neutral format.

- **State bits (libgobj)**: the statebits of the flight objects become node masks. The `defaultState` of the model is the state of the original `drawobj` call (body, landing gear and weapons). The state filter of the root of the model applies it.
- **Modes**: these modes are material flags: culled back faces, transparency, no depth writes (flames). Subfaces (OpenFlight) and layers (pfb, dwb) are `decal` materials. The renderer draws them with a polygon offset.
- **YAODL execution**: the loader executes the YAODL objects as the original does. It pushes and pops the attributes for each element. It records the draw calls into meshes. It applies the matrices to the vertices.
- **YAODL extras**: the loader tessellates the NURBS surfaces. It ignores their trimming curves. The shader makes the sphere maps. The CPU makes the linear texture coordinates.
- **Switches and LODs**: a sequence shows its first frame. A LOD keeps its ranges. A switch keeps its value.
- **Billboards**: the billboard faces (OpenFlight templates 2 and 4) and the pfb billboards become Billboard nodes at their centers. These nodes turn to the eye.
- **Encrypted data**: the loaders decrypt the coordinates of the version 2 pfb files and the textures of the F-18 demo. Some copies of the F-18 textures have the encryption mark, but they are not encrypted. The loader keeps the smoother image.
- **Orientation**: the root node of a Y-up format (OBJ, libgobj, YAODL, flip, Y-up dwb) turns to Z-up.

## Materials (lighting models)

- `Unlit`: the color without change.
- `Phong`: per-pixel Blinn-Phong with one directional light, ambient light, emission and linear fog. On a two-sided face, the normal turns to the eye, whatever the winding (two-sided lighting).
- **Common options** (all models): vertex colors (lmcolor or color material), diffuse texture, alpha masks and blending, decals, sphere maps, no depth writes, no depth test (`depthTest`), no fog (`fog`).
- **Multiply** (`AlphaMode::MULTIPLY`): the color is multiplied onto what is drawn under it, two times (blend `DST_COLOR`, `SRC_COLOR`). Thus, a grey of 0.5 changes nothing: a texture with a mean of 0.5 adds detail and keeps the brightness. The alpha, the fade and the fog bring the color to this grey. The items are drawn after the opaque items, with no depth writes. The GPU interface has the blend `BlendMode::MODULATE`.
- **Scroll** (`uvScroll`): the texture coordinates move by this value each second, with the time of the environment (waves on water).
- **Fade** (`fadeStart`, `fadeEnd`): the alpha goes from 1 at `fadeStart` to 0 at `fadeEnd`, distances from the eye.
- `PaletteRamp`: the lighting of the 8-bit games (Strike Commander and others).
  - The intensity is `rampAmbient + rampLight × max(N·L, 0)`.
  - The red of the vertex colors gives the palette index of the face. The index and the intensity select the shade in a table of 256 colors × 32 intensities. This table is the image of the material. The loader makes it from the ramps of the palette.
  - With `rampTextured`, the shader multiplies a texture by the intensity.
  - With `indexImage`, the material has an image of palette indices. The shader shades each texel along its ramp. Then it filters the texels (bilinear filter in the shader). With `vertexColors`, the red of the vertex colors gives the intensity. Without `vertexColors`, the light gives the intensity.
  - With `indexAtlasColumns` and `indexAtlasRows`, `indexImage` is an atlas of equal cells. The green and the blue of the vertex colors give the cell. The alpha gives the log2 of the width and the height of the image in the cell. The filter stays in this image.
- **Two shaders**: the renderer compiles its shader two times. The second shader has no `discard`. The materials that can discard a fragment use the first shader: alpha test, alpha mask, a layer on a face (`depthEqual`), a palette index texture. All the other materials use the second shader. A GPU that removes the hidden fragments before the shader (Apple, other tile GPUs) does it only for a shader without `discard`.
- **Shadow mask**: the shadow pass culls with the camera mask and `RenderOptions::shadowMask`. When the mask of a node has no bit of this mask, the node and its children cast no shadow. The shadow pass does not go into this node.
- **Animated textures**: when `frames` is more than 1, `diffuseImage` is a strip of frames from top to bottom. The shader shows the frames one after the other at `framesPerSecond`. It uses the time of the environment (`Environment::time`). The application sets this time.
- **No textures**: this applies when the textures option is off, and always in wireframe.
  - The mean color of the opaque texels replaces each texture. Thus, the lines keep the color of their faces.
  - The renderer does not draw the layers on a face at the same depth (`depthEqual` decals, `indexImage`).

## Virtual reality (`r4::xr`)

`r4nkine_xr` is a separate library. Only the programs that show VR link the OpenXR loader.

- `xr::Session::create` uses the GL context of the device. The binding is `XR_KHR_opengl_enable` on Windows (WGL). The other systems are not done.
- Each eye has its own swapchain. The renderer draws the eye into a target of R4nkine (MSAA, `Settings::samples`). `endFrame` resolves it and copies it into the image of the swapchain (`Device::copyRenderTarget`). The images of the swapchain are render targets with `RenderTargetDesc::externalColor`.
- The swapchain is sRGB when the runtime has it. The renderer writes the colors of the screen, and the GL backend does not enable `FRAMEBUFFER_SRGB`. Thus, the headset shows the same colors as the window.
- The reference space is STAGE (origin on the floor) or else LOCAL. `Settings::seated` always selects LOCAL: the origin is the head when the session starts, as in a cockpit. `Session::setOrigin` puts the tracking space (Y up) in the world. The default is `axes::fromYUpMatrix()`.
- `Session::showScreen` puts a flat screen in front of the eyes (a quad layer of OpenXR). `endFrame` copies its source target into the swapchain of the screen. `endFrame(false)` gives the screen without the eyes: the menus and the films of a game. `Device::copyRenderTargetToWindow` copies an eye into the window (a mirror).
- The projection of each eye is the asymmetric frustum of the runtime. The renderer culls and makes the shadows for each eye.
- The controllers are OpenXR actions on the two hands: the grip and aim poses, the trigger, the squeeze, the thumbstick, the primary and secondary buttons, the click of the thumbstick, the menu, and the vibration. Bindings are suggested for the Khronos simple controller, Oculus Touch, Valve Index, HTC Vive and Windows Mixed Reality. `Session::controller` gives their state at each `beginFrame`, `Session::vibrate` a pulse.
- In r4fly, the left thumbstick walks in the direction of the head (the left trigger makes it faster). The right thumbstick turns by steps of 30 degrees and moves up or down. B or Y goes back to the start. A line shows the ray of each controller.
- In r4fly, `-vr` or the `v` key starts the headset. The viewer stands at the eye of the trackball. The mouse moves the viewer in the world. The window keeps its own view and the GUI.

## Roadmap

| Step | Content | State |
| --- | --- | --- |
| 1 | the base: math, `r4::gpu` and the GL 3.3 backend, Model, OBJ/MTL, SGI and PPM loaders, scene graph with culling and LOD/Switch, Phong renderer, r4fly, tests | **done** |
| 2 | instancing in the renderer (one draw for equal mesh and material), `Instancer` node for thousands of copies (forests), Billboard, PNG/JPEG with stb_image, glTF 2.0 | **done** |
| 3 | the old formats, ports from legacy_opengl_demo: libgobj (flight), YAODL (powerflip, flip), flip .bin, pfb, dwb, OpenFlight, gset; 5551E images; all the demos in r4fly | **done** |
| 3b | `r4::ui`, the GUI of perfly drawn through `r4::gpu`; r4fly with its panels: settings, scene graph, performance; render options in the renderer (culling, freeze, sort, instancing, textures, lighting, LOD scale) and CPU times | **done** |
| 4 | RealSpace in libRealSpace (`src/r4bridge`): RSEntity to Model, `PaletteRamp` material, block terrain with LOD and seams, quadtree of the blocks, texture atlas, outside rings, forests, cities, r4objviewer | **done** |
| 4b | renderer: shadow map, fog, texture scalers, anisotropic filter, mipmaps, palette index textures, animated textures, shadow mask, compact placements | **done** |
| 5 | libRealSpace integration: `neosc_r4`, the game drawn only by R4nkine in a core context: screen, 320 x 200 screen, renderer, flight on the scene graph | **done** |
| 6 | a second backend (SDL3 GPU: Vulkan, Metal, D3D12), shaders compiled to SPIR-V | not done |
| later | culling in threads (APP/CULL/DRAW as in Performer); occlusion culling (horizon, occlusion queries or Hi-Z) | not done |
| game | APP traversal with node callbacks, trigger volumes connected to the message bus of libRealSpace, areas as nodes and scenes as switches: see [GAME_INTEGRATION.md](GAME_INTEGRATION.md) | **done** |
| game 2 | ISECT queries (segments and rays, a BVH for each mesh, the ISECT mask; example `pick`): done. The fixed time step of APP (`FixedStep`, example `drive`): done. The ground height and the collisions of the game with ISECT, APP at the fixed time step in the game, views that do not draw, for a server: not done | in progress |
| audio | `r4nkine_audio`: sound with OpenAL Soft, sources and streams, sound sources as nodes of the graph, a listener on the camera or the head, updated after APP; r4fly `-sound`: see [AUDIO.md](AUDIO.md) | **done** (and in libRealSpace: `R4Mixer`, `R4SoundFx`, `r4soundplayer`) |
| OBJ groups | the OBJ loader keeps the structure of the file: each `o` a named Group node, each `g` in it a named Group node with its meshes by material, the groups `lodN` a LOD node (done). Above a number of groups (for example 256, the exports of CAD), the meshes are merged by material, as now. OBJ has no transforms: a group has no pivot (the center of its bounds can be one). `g` with several names: the first name, or the full line. The smoothing groups `s` are not parts. | not done |
| standard viewer | `render::Viewer` after the 3D guidelines of Indigo Magic: INSPECT (the user holds the scene), WALK (ISECT: the ground, the steps, the walls) and FLY; rotate, pan, dolly, the held keys, seek (ISECT), teleport, turnAbout, home; `viewer_sdl.h` (the mouse and the trackpad, the pointers, the mouse look); `xr::ViewerControls` (stick, turn by steps, teleport, the grab of the world with one or two hands): done, examples `town` and `pick`, r4fly (its view, its VR, a click selects with ISECT, `Faces::SHOWN`). The selection of the guidelines (Ctrl click, lead object, bounding box, the path in `Hit`), the manipulators: not done | in progress |
| animation nodes | nodes that change with the time or with the code of the application, and do not merge into static meshes. A Sequence node: it shows one child at a time, with a duration for each child, loops and forward or swing mode (OpenFlight animated groups: done, a `scene::Switch` with the times of its children). DOF and Switch nodes with names, that the application controls (OpenFlight DOF, records 14, and Switch, record 96: landing gear, control surfaces, damage states). Animation channels on the model: a target node, a property (translation, rotation, scale, color, visible child), the keys and the interpolation. glTF animations, VRML 2 (`TimeSensor`, interpolators and `ROUTE`) and Open Inventor (`SoRotor`, `SoPendulum`, `SoShuttle`, `SoBlinker`, simple engines) go into these channels. Later: OpenFlight light points (flashing, rotating), mesh deformation (`CoordinateInterpolator`). Not planned: VRML `Script` and the sensors of interaction. | in progress |

## RealSpace (libRealSpace)

libRealSpace reads the data of the game. The code that connects it to R4nkine is in libRealSpace, on its `r4nkine` branch: `src/r4bridge`, `src/r4game`, `src/executables/r4objviewer` and `src/executables/neosc_r4`. `cmake/R4nkine.cmake` adds R4nkine from a local folder (`R4NKINE_DIR`) or from GitHub (FetchContent).

**r4bridge** converts the data of libRealSpace into R4nkine models:

- `toModel`: an `RSEntity` becomes a model, as `SCRenderer::drawModel` draws it. The LODs become a LOD node. The faces have a color pass, a texture pass and a transparent pass. Animated textures keep all their frames.
- `terrainModel`: the terrain of an `RSArea`.
  - Each block is a LOD node over the three levels of `RSArea`, with its seams.
  - A quadtree groups the blocks. Far groups show one merged mesh of their LVL2 blocks.
  - One atlas of palette indices contains all the textures of the terrain. The textures use the palette ramps, as the vertices do.
  - Outside the map, a collar and two rings of tiles continue the border to the edge of the world (4 times the map).
- `overlayModel`: the runways.
- `forestChunks`, `plantForest`, `treeModel`: the forests, from the green terrain or from the woods painted in the textures.
- `cityModel`: the buildings on the textures of cities, harbors, villages and farms.
- `groundHeight`: the height of the ground on the LVL0 triangles as `terrainModel` draws them. `RSArea::getY` gives incorrect heights.
- `onGround`: it puts an object on the ground. It only raises a flying object.

**r4objviewer** shows the objects, the missions and the worlds of Strike Commander and Tactical Operations. It has the GUI of r4fly. Its options are in `README_R4NKINE.md` of libRealSpace.

## Integration in libRealSpace (step 5)

`neosc_r4` is neosc drawn by R4nkine. The code is in `src/r4game` of libRealSpace. libRealSpace has virtual methods for the display of `RSVGA`, `Loader` and `SCStrike`, a factory for `SCStrike` (`SCStrike::setFactory`) and the virtual method `SCStrike::createMission`. The behavior of neosc does not change.

- **Context**: OpenGL 3.3 core (4.1 core on macOS). The game makes no GL call. Only R4nkine uses the context.
- **Screen** (`R4Screen`, `R4VGA`, `R4Loader`): the window, the post process, the 320 x 200 screen and the loading screen. The 320 x 200 screen is an overlay over the 3D. Its index 255 is clear.
- **Renderer** (`R4Renderer : SCRenderer`): it overrides all the methods that draw.
  - It has its own model matrix stack (`pushMatrix`, `translateMatrix`, `rotateMatrix`, `scaleMatrix`, `popMatrix`). `SCRenderer` has these methods. The game code that used the GL matrix stack uses them now.
  - It keeps the calls of the game: the models with their matrix, the effects (billboards, sprites, particles, tracers, effect triangles, textured quads, clouds, lines, points) as triangles batched by state, the sky, the graphs of the scenes.
  - A pass of the renderer draws them with the camera of the game. The pass occurs before a change of view, before the 320 x 200 screen and at the end of the frame.
  - The view of the target camera has its own render target (107 x 75). The renderer reads it back for the cockpit (`readRenderToTexture`).
- **Mission** (`R4Mission : SCMission`): the graph of the mission lives as long as the mission. It has the terrain, the areas, the scenes, a node for each plane, mission object and simulated object, and the triggers of the areas. Its APP step sets the nodes from the game. See [GAME_INTEGRATION.md](GAME_INTEGRATION.md).
- **Flight** (`R4Strike : SCStrike`): the view. It runs the APP step of the mission one time for each frame, after the camera. It puts the graph in the same pass as the effects and the cockpit.
- **Timer** (`R4Timer`): the time of each frame from the high resolution counter, at all frame rates.
- **Panels**: `R4Panel` shows the performance and the render options. `R4ConfigPanel` (Ctrl+F11) changes the options of `config.ini` and the inputs of the actions: keys, buttons and axes of the controllers and joysticks, with the deadzone, the curve and the inversion of each axis.
