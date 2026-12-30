// r4/assets/model.h - the format every loader produces, a tree of nodes, meshes, materials and images, independent of the GPU.
// Z-up, in meters (r4/axes.h): the loaders of Y-up formats turn their root node by axes::fromYUpMatrix().
#pragma once

#include "r4/math.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace r4::assets {

// rows from the bottom (OpenGL order), 8 bits per channel
struct Image {
    std::string name;
    int width = 0;
    int height = 0;
    int channels = 0; // 1 grey, 2 grey+alpha, 3 RGB, 4 RGBA
    std::vector<uint8_t> pixels;
    bool clampS = false; // else repeated
    bool clampT = false;
    bool mipmaps = true;
    // the texels drawn as squares (point sampling), when the image is made bigger or smaller
    bool nearestMag = false;
    bool nearestMin = false;
    bool valid() const {
        return width > 0 && height > 0 && channels > 0;
    }
};

enum class Shading {
    UNLIT,
    PHONG,
    // the palette index in the red of the vertex colors, the image the table of the shades (256 colors x 32 intensities)
    PALETTE_RAMP,
};

// MASK: cut under alphaCutoff; BLEND and ADDITIVE: drawn after the opaque, from far to near
enum class AlphaMode {
    NONE,
    MASK,
    BLEND,
    ADDITIVE,
    // 2 x the color x what is drawn under it: a grey of 0.5 changes nothing; the alpha, the fade and the fog bring the color to
    // this grey (a detail texture on a terrain, waves on water). Drawn after the opaque items, without depth writes.
    MULTIPLY
};

struct Material {
    std::string name;
    Shading shading = Shading::PHONG;
    Vec4 diffuse{0.8f, 0.8f, 0.8f, 1.0f};
    Vec3 ambient{0.2f, 0.2f, 0.2f};
    Vec3 specular{0, 0, 0};
    Vec3 emissive{0, 0, 0};
    float shininess = 16;
    int diffuseImage = -1;  // an index in Model::images
    int emissiveImage = -1; // an index in Model::images; it multiplies the emissive color
    // a tangent space normal map (OpenGL convention, +Y up), an index in Model::images; normalScale scales its X and Y
    int normalImage = -1;
    float normalScale = 1;
    // glTF: the metal in blue and the roughness in green multiply metallic and roughness; the ambient occlusion in red (its
    // strength: 1 the full texture, 0 none). Indices in Model::images.
    int metallicRoughnessImage = -1;
    int occlusionImage = -1;
    float occlusionStrength = 1;
    bool sphereMap = false;
    // the BLEND texture environment of OpenGL 1 with a white blend color: the grey of the texture takes the color to white,
    // and its alpha multiplies the alpha (the clouds and the sky of OpenFlight); else the texture multiplies the color
    bool textureBlend = false;
    // the texture multiplies the emission too, as OpenGL 1 (GL_MODULATE: the whole lit color times the texel): a lamp of an old
    // database, its emission white, shows its picture fully lit. Off (glTF): the emission is added after the texture.
    bool textureModulatesEmission = false;
    // a detail texture (an index in Model::images): seen where diffuseImage is magnified, it adds its grey minus 0.5 to the
    // color, or with detailModulate multiplies the color by 2 x its grey. It repeats detailScale times on diffuseImage, and
    // comes in from 1 to 16 screen pixels a texel of diffuseImage.
    int detailImage = -1;
    float detailScale = 16;
    bool detailModulate = false;
    AlphaMode alpha = AlphaMode::NONE;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    bool vertexColors = false;
    bool depthWrite = true;
    // BLEND writing the depth all the same
    bool blendDepthWrite = false;
    // drawn only where the depth equals the one already there (the GL_EQUAL decals)
    bool depthEqual = false;
    // the texels under this alpha dropped, whatever the alpha mode
    float alphaTest = 0;
    // drawn over the coplanar faces drawn before it
    bool decal = false;
    // with decal: the level of the decal, a higher level drawn over a lower one (the subfaces of the subfaces of OpenFlight)
    int decalLevel = 1;
    // the bin of its draws, the lower first, as the bins of Performer; below 0 the background bins, drawn before all the others, blended or not
    int drawOrder = 0;
    // off: drawn whatever the depth already there
    bool depthTest = true;
    // off: never in the fog of the environment
    bool fog = true;
    bool castShadows = true;
    bool receiveShadows = true;
    // PALETTE_RAMP: the intensity is rampAmbient + rampLight * max(N.L, 0)
    float rampAmbient = 0.375f;
    float rampLight = 0.625f;
    bool rampTextured = false;
    // PALETTE_RAMP: an image of palette indices (red) and alpha, each texel shaded along the ramp of diffuseImage; the intensity is the red of the vertex colors with vertexColors
    int indexImage = -1;
    // indexImage as a grid of equal cells, columns x rows; the cell of a vertex is the green + 256 x blue of its color, the log2 of the width and height of its image in that cell the low and high nibbles of its alpha
    int indexAtlasColumns = 0;
    int indexAtlasRows = 0;
    // diffuseImage as frames stacked from top to bottom, shown in turn
    int frames = 1;
    float framesPerSecond = 0;
    // a PBR material (glTF) with roughness >= 0: it reflects the environment of the renderer, with the Fresnel effect. A metal
    // (metallic 1) has no diffuse light: its color is its reflection and its highlight. roughness < 0: Phong only.
    float metallic = 0;
    float roughness = -1;
    // the texture coordinates move by uvScroll each second (the time of the environment)
    Vec2 uvScroll{0, 0};
    // fadeEnd > fadeStart: the alpha goes from 1 at fadeStart to 0 at fadeEnd, distances from the eye
    float fadeStart = 0;
    float fadeEnd = 0;
};

enum class Primitive {
    TRIANGLES,
    LINES,
    POINTS
};

// one vertex format for every mesh, so that any mesh goes with any material
struct Vertex {
    Vec3 position;
    Vec3 normal;
    Vec2 uv;
    uint32_t color = 0xffffffffu; // RGBA, R in the low byte
};

struct Mesh {
    std::string name;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    Primitive primitive = Primitive::TRIANGLES;
    int material = -1; // -1: the default material
    Box bounds;
    void computeBounds();
    // smooth across the edges whose faces meet under creaseDegrees, split beyond
    void computeNormals(float creaseDegrees = 60);
};

enum class NodeKind {
    GROUP,
    SWITCH,
    LOD,
    BILLBOARD
};

// the ISECT bit of what stops a body (the ground, the walls): an object of decor that a vehicle goes through has not it
constexpr uint32_t ISECT_SOLID = 1u;

struct Node {
    std::string name;
    NodeKind kind = NodeKind::GROUP;
    Mat4 local;
    std::vector<int> meshes;
    std::vector<int> children;
    // drawn when it meets the state of the camera
    uint32_t mask = 0xffffffffu;
    // the ISECT mask of its scene node (r4/scene/isect.h): an OpenFlight object with *PF NO_COLL has not ISECT_SOLID
    uint32_t isectMask = 0xffffffffu;
    int switchValue = -1; // -1 all, -2 none
    // SWITCH with masks (OpenFlight): switchWords words for each mask, the bit i of a mask shows the child i; switchValue is
    // then the mask shown (a digit of seven segments: a mask for each figure)
    std::vector<uint32_t> switchMasks;
    int switchWords = 0;
    // SWITCH that is a sequence (an animated group of OpenFlight): the children are shown in turn, the child i during
    // seqTimes[i] seconds; seqSwing: forward then backward; seqLoops: the count of the loops (0: always)
    std::vector<float> seqTimes;
    bool seqSwing = false;
    int seqLoops = 0;
    std::vector<float> lodRanges; // child i in [ranges[i], ranges[i+1])
    Vec3 lodCenter;
    bool hasLodCenter = false;
    // BILLBOARD: turned to the eye about Z (axis) or about Z and X (point), made facing -Y
    bool billboardPoint = false;
};

// A route of the SGI demos, in the *PF comments of an OpenFlight file: a group with ROUTE, an object of points (faces of one vertex),
// each with UNITS, SPEED, P and R; HOST_RT: the eye travels it; HOST_START: the route of the start; an external reference in the
// group: the model that travels it. A vehicle of a config of perfly (.perfly) is a route too: its path of perfly (.path) in points.
struct RoutePoint {
    Vec3 position;         // in the space of the route
    float speed = 0;       // units of the model a second, from there
    float pitch = 0;       // degrees
    float roll = 0;        // degrees, the right side down
    bool straight = false; // STR=1
    float wait = 0;        // seconds stopped there (WAIT=)
};
struct Route {
    std::string name;
    int node = -1;        // the node of the route: its points are in its space
    int vehicle = -1;     // the node of the model that travels it, under the route; -1: none
    Mat4 toModel;         // from the space of the route to the space of the model
    bool host = false;    // the eye travels it: HOST_START, HOST_RT, or a route without a vehicle
    bool start = false;   // the route of the start
    bool closed = false;  // its last point is its first
    float smoothTime = 0; // seconds: the eye follows the turns of the route with this delay (SMOOTH_TIME=)
    // a path of perfly: one speed for all the points (theirs; below 0: backward along the route), reached with acceleration (units
    // a second squared, 0: at once); else the speed of each point, at once
    bool pathSpeed = false;
    float acceleration = 0;
    std::vector<RoutePoint> points;
};
// A zone of the SGI demos (*PF ZONE_ABOX or ZONE_GBOX on an object of an OpenFlight file, as the loader of Intersim): a volume
// that shows or hides the group of the object (its parent) as the eye is in it or not. The object is not drawn and not hit.
// The volume is in the space of the group: a box along its axes (ABOX), or the planes of the faces of the object (GBOX, or an
// ABOX turned by a matrix). A program that does not test the zones shows all the groups.
struct Zone {
    int node = -1;            // the group switched
    bool switchOn = true;     // SWITCH_ON: the group is drawn only while the eye is in the volume; SWITCH_OFF: not while it is in
    std::vector<Vec4> planes; // the point p is in the volume when dot(xyz, p) + w <= 0 for each plane
    Mat4 toModel{1.0f};       // from the space of the group to the space of the model
    bool contains(Vec3 p) const;
};

// a view saved in the file (the eyepoints of OpenFlight)
struct View {
    std::string name;
    Vec3 eye;
    float heading = 0; // degrees, 0 along +Y, positive to the left
    float pitch = 0;   // degrees, positive up
    float fov = 0;     // degrees, 0: not given
    bool start = false; // the view at the start (a config of perfly: -p and -e)
    bool walk = false;  // with start: the eye on the ground (perfly -d), else it flies
};

// a view tied to a vehicle (the tether views of perfly): the eye at offset in the frame of its route (Y forward, Z up), turned by
// hpr (degrees: heading, pitch, roll) from the way it goes
struct Tether {
    std::string name;
    Vec3 offset{0.0f};
    Vec3 hpr{0.0f};
};

// a transform that moves by itself (the engines of Open Inventor): the local matrix of its node at a time, in seconds.
// ROTOR turns about axis0 from angle0, speed turns each second; PENDULUM swings from the rotation 0 to the rotation 1 and back,
// SHUTTLE from translation0 to translation1 and back, speed times each second (smooth at the ends).
struct Animator {
    enum class Kind {
        ROTOR,
        PENDULUM,
        SHUTTLE
    };
    Kind kind = Kind::ROTOR;
    int node = -1;
    Vec3 axis0{0, 0, 1};
    float angle0 = 0; // radians
    Vec3 axis1{0, 0, 1};
    float angle1 = 0;
    Vec3 translation0{0.0f};
    Vec3 translation1{0.0f};
    float speed = 1;
};
Mat4 animatorMatrix(const Animator &a, double seconds);

struct Model {
    std::string source;
    std::vector<Node> nodes; // nodes[0] is the root
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<Image> images;
    // the state drawn when the camera gives none
    uint32_t defaultState = 0xffffffffu;
    std::vector<Route> routes;
    std::vector<View> views;
    std::vector<Animator> animators;
    std::vector<Zone> zones;
    std::vector<Tether> tethers;
    Box bounds() const;
};

// from under the node parent of into, at the matrix local: a copy of from (its nodes, meshes, materials, images, routes, views,
// animators, zones and tethers, their places in the space of into); the index in into of the root of from
int appendModel(Model &into, const Model &from, int parent, const Mat4 &local);

// by the extension of the file; null, and *error, when it cannot be read
std::shared_ptr<Model> loadModel(const std::string &path, std::string *error = nullptr);
std::vector<std::string> modelExtensions();

// the folders searched for the files a model names, as pfFilePath
void addSearchPath(const std::string &folder);
const std::vector<std::string> &searchPaths();
// as given, then by its base name in dir, ../textures, textures and the search paths; empty when not found
std::string findAsset(const std::string &dir, const std::string &name);

// The sky of the old databases is a model as the others: a dome, a ring or a plane of clouds over the town, lit by the sun and
// casting its shadow on everything under it. Its materials become unlit, without shadows cast or received: a material or a texture
// named sky, skydome, skybox, cloud or clouds (in any case, with digits and an extension: clouds.pfi, sky.int, cloud5.inta). Gives
// the count of the materials changed.
int markSky(Model &model);

// SGI, PPM/PGM, 5551E, PNG, JPEG, BMP, TGA, GIF, by their content
bool loadImage(const std::string &path, Image &image, std::string *error = nullptr);
bool decodeImage(const uint8_t *data, size_t size, Image &image, std::string *error = nullptr);

// the Wavefront OBJ (and its MTL materials) from a file
std::shared_ptr<Model> loadOBJ(const std::string &path, std::string *error);
// the .d objects of the SGI flight simulator (libgobj, text form)
std::shared_ptr<Model> loadGObj(const std::string &path, std::string *error);
// the YAODL objects of powerflip and flip (.ydl, .defs)
std::shared_ptr<Model> loadYAODL(const std::string &path, std::string *error);
// the .bin objects of flip (quadrilaterals with normals)
std::shared_ptr<Model> loadFlipBin(const std::string &path, std::string *error);
// the binary files of IRIS Performer (.pfb, versions 1 and 2)
std::shared_ptr<Model> loadPFB(const std::string &path, std::string *error);
// the Designer's Workbench files (.dwb) of the F-18 demo
std::shared_ptr<Model> loadDWB(const std::string &path, std::string *error);
// the line drawings of the Mekton demo (.gset)
std::shared_ptr<Model> loadGSet(const std::string &path, std::string *error);
// OpenFlight (.flt), versions 11, 12 and 14.2, with its external references
std::shared_ptr<Model> loadFLT(const std::string &path, std::string *error);
// the SuperViewer model files of SGI (.sv): materials, textures, models of polygons (concave ones too)
std::shared_ptr<Model> loadSV(const std::string &path, std::string *error);
std::shared_ptr<Model> loadInventor(const std::string &path, std::string *error);
// the binary models of Softimage 3D (.hrc): polygon meshes, materials and hierarchy
std::shared_ptr<Model> loadHRC(const std::string &path, std::string *error);
// an aircraft file of the SGI flight demos (.ad): its model (MODELFILE) turned from Z down to Z up, its moving parts at their joints
// (SWING, PITCHROLL, WHEEL) and its stores (HARDPOINT)
std::shared_ptr<Model> loadAircraft(const std::string &path, std::string *error);
// a config file of perfly (.perfly): a scene of its models (cmdline), its places (loc: views), its start (-p, -e, -d: the start
// view), its vehicles on their paths (vehicle: routes) and its tether views (tetherview); its search paths (-F) are added
std::shared_ptr<Model> loadPerfly(const std::string &path, std::string *error);
// a path of perfly (.path, the pfuPath of libpfutil), a command on each line, # for a comment:
//   speed V A                      the speed V (units a second; below 0 backward along the path), reached with the
//                                  acceleration A (units a second squared)
//   line x0 y0 z0 x1 y1 z1         a straight line
//   fillet R                       an arc of radius R between the line before and the line after, tangent to the two
//   close                          the path loops: the end goes back to the start
// The arcs become short lines (steps of 2 degrees at most); closed, the first point is not repeated.
struct PerflyPath {
    std::vector<Vec3> points;
    bool closed = false;
    float speed = 10;
    float acceleration = 10;
};
bool parsePerflyPath(const std::string &text, PerflyPath &path, std::string *error = nullptr);
bool loadPerflyPath(const std::string &file, PerflyPath &path, std::string *error = nullptr);
// glTF 2.0 (.gltf, .glb)
std::shared_ptr<Model> loadGLTF(const std::string &path, std::string *error);
// the other formats, read by Assimp when R4nkine is built with it (R4_WITH_ASSIMP); loadModel uses it for the extensions without a loader
std::shared_ptr<Model> loadAssimp(const std::string &path, std::string *error);
// the extensions Assimp reads; empty without Assimp
std::vector<std::string> assimpExtensions();

} // namespace r4::assets
