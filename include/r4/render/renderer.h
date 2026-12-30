// r4/render/renderer.h - culls the graph, sorts the draws by state (the transparent from back to front) and draws runs of the same mesh, material and pipeline as one instanced draw.
#pragma once

#include "r4/axes.h"
#include "r4/assets/model.h"
#include "r4/gpu/device.h"
#include "r4/math.h"
#include "r4/scene/node.h"
#include "r4/scene/isect.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace r4::render {

struct GpuMesh {
    gpu::BufferHandle vertices;
    gpu::BufferHandle indices;
    uint32_t indexCount = 0;
    assets::Primitive primitive = assets::Primitive::TRIANGLES;
    Sphere bounds;
    Box box;
    std::string name;
    // its normals point to its center: a sky dome, a skybox, or a room seen from inside; as large as the scene, it is a sky
    // and casts no shadow
    bool inward = false;
    // a copy of its triangles on the CPU, for the ISECT queries (RenderOptions::isectTriangles); null for lines, points, or off
    std::shared_ptr<const scene::TriangleSet> triangles;
};

// the textures of a model, freed with the last of its materials
struct ModelTextures {
    ModelTextures(gpu::Device &device, std::shared_ptr<std::unordered_map<uint32_t, Vec4>> means);
    ~ModelTextures();
    ModelTextures(const ModelTextures &) = delete;
    ModelTextures &operator=(const ModelTextures &) = delete;

    gpu::Device &device;
    std::shared_ptr<std::unordered_map<uint32_t, Vec4>> means;
    std::vector<gpu::TextureHandle> textures;
};

struct MaterialInstance {
    assets::Material params;
    gpu::TextureHandle texture;
    gpu::TextureHandle indexTexture;
    gpu::TextureHandle emissiveTexture;
    gpu::TextureHandle normalTexture;
    gpu::TextureHandle metallicRoughnessTexture;
    gpu::TextureHandle occlusionTexture;
    gpu::TextureHandle detailTexture;
    gpu::BufferHandle uniforms;
    std::shared_ptr<ModelTextures> modelTextures;
    uint32_t id = 0; // for sorting
};

struct Camera {
    Vec3 position;
    Mat4 view;
    Mat4 projection;
    uint32_t mask = 0xffffffffu;
    float znear = 0.1f;
    float zfar = 1000.0f;
    void lookAt(Vec3 eye, Vec3 center, Vec3 up = axes::kUp) {
        position = eye;
        view = glm::lookAt(eye, center, up);
    }
    void perspective(float fovyDeg, float aspect, float n, float f) {
        znear = n;
        zfar = f;
        projection = glm::perspective(radians(fovyDeg), aspect, n, f);
    }
};

struct Environment {
    Vec3 lightDirection{-0.4f, -0.3f, -0.85f}; // where the light goes, in world space
    Vec3 lightColor{1, 1, 1};
    Vec3 ambient{0.25f, 0.25f, 0.28f};
    Vec4 clearColor{0.08f, 0.09f, 0.14f, 1};
    bool fog = false;
    Vec3 fogColor{0.6f, 0.65f, 0.75f};
    float fogStart = 100;
    float fogEnd = 1000;
    float time = 0; // seconds, for the animated textures
    // multiplies the emission of the materials: 0 none, 1 as the files give it (the self-lit facades of the town of perfly)
    float emission = 1;
    // what the PBR materials reflect (Material::roughness >= 0): a sky over the horizon, a ground under it, along the up axis
    Vec3 envSky{0.32f, 0.46f, 0.72f};
    Vec3 envHorizon{0.86f, 0.88f, 0.92f};
    Vec3 envGround{0.16f, 0.15f, 0.14f};
};

constexpr int kMaxShadowCascades = 4;

struct RenderOptions {
    // off: the pass keeps the color and the depth of its target, for a host that drew before
    bool clear = true;
    bool frustumCulling = true; // off: everything drawn
    bool freezeCulling = false; // the culling and the LODs keep the eye of the moment it was set
    bool sortByState = true;    // off: in the order of the graph
    bool instancing = true;     // off: one draw per item
    bool textures = true;
    bool lighting = true; // off: everything unlit
    float lodScale = 1;   // multiplies the distances of the LODs and instancers
    // the normal of the face instead of those of the vertices
    bool flatShading = false;
    // PALETTE_RAMP lit at the vertices and interpolated; the back of a two-sided face lit by its face normal
    bool rampGouraud = false;
    // for the textures uploaded from then on; 1: off
    float anisotropy = 1;
    // for the meshes uploaded from then on: a copy of their triangles on the CPU, for the ISECT queries (r4/scene/isect.h)
    bool isectTriangles = true;
    // the shadow maps: orthographic views from the light over the view up to shadowDistance, faded at its end
    bool shadows = false;
    // of each cascade; their maps are the tiles of one texture (2 x 1 for 2 cascades, 2 x 2 for 3 and 4), at most as large as the GPU allows
    int shadowMapSize = 2048;
    float shadowDistance = 200;
    // 1 to kMaxShadowCascades: the view cut by the distance, a map for each part. The last one ends at shadowDistance, each of the others
    // shadowCascadeRatio times nearer than the next: fine shadows near the eye, coarse ones far away
    int shadowCascades = 1;
    float shadowCascadeRatio = 4;
    // how far towards the light the casters are taken beyond the view covered
    float shadowCasterReach = 2000;
    // the state of the shadow pass, with the mask of the camera: a node whose mask shares no bit with it casts no shadow, nor its children
    uint32_t shadowMask = 0xffffffffu;
    // the part of the light the unlit materials lose in the shadow
    float shadowStrength = 0.5f;
    // against the acne, in texels of the cascade: the receivers pushed along their normal, and towards the light
    float shadowNormalOffset = 1.5f;
    float shadowBias = 1;
};

struct RenderStats {
    uint32_t nodesVisited = 0;
    uint32_t nodesCulled = 0;
    uint32_t drawables = 0;
    uint32_t instancesVisited = 0;
    uint32_t instancesCulled = 0;
    uint32_t opaqueItems = 0;
    uint32_t transparentItems = 0;
    // the draws of the casters, in all the cascades
    uint32_t shadowCasters = 0;
    double shadowMs = 0; // its cull included
    double cullMs = 0;   // CPU times of the frame
    double sortMs = 0;
    double uploadMs = 0;
    double drawMs = 0;
    gpu::FrameStats gpu;
};

class Renderer {
public:
    explicit Renderer(gpu::Device &device);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;

    gpu::Device &device() {
        return device_;
    }

    // its parts for an Instancer: scene::collectParts(*upload(model))
    // nodes: the node of each node of the model, by its index (to animate one: a vehicle of a route)
    scene::NodePtr upload(const assets::Model &model, std::vector<scene::NodePtr> *nodes = nullptr);
    std::shared_ptr<GpuMesh> uploadMesh(const assets::Mesh &mesh);
    // the textures of the material, by role, besides its diffuse texture and its index texture
    struct MaterialTextures {
        gpu::TextureHandle emissive;
        gpu::TextureHandle normal;
        gpu::TextureHandle metallicRoughness;
        gpu::TextureHandle occlusion;
        gpu::TextureHandle detail;
    };
    std::shared_ptr<MaterialInstance> createMaterial(const assets::Material &m, gpu::TextureHandle texture = {}, gpu::TextureHandle indexTexture = {}, const MaterialTextures &more = {});
    gpu::TextureHandle uploadImage(const assets::Image &image, bool mipmaps = true);

    // the viewport in pixels, from the bottom left
    void render(scene::Node &root, const Camera &camera, int x, int y, int width, int height);

    Environment &environment() {
        return env_;
    }
    RenderOptions &options() {
        return options_;
    }
    void setWireframe(bool on) {
        wireframe_ = on;
    }
    // a render target, or the window when the handle is null
    void setTarget(gpu::RenderTargetHandle target) {
        target_ = target;
    }
    gpu::RenderTargetHandle target() const {
        return target_;
    }
    bool wireframe() const {
        return wireframe_;
    }
    const RenderStats &stats() const {
        return stats_;
    }
    const std::string &error() const {
        return error_;
    }

private:
    // one draw: its matrix in world, or count matrices from first in bulk_ (the instances of an Instancer)
    struct DrawItem {
        GpuMesh *mesh;
        MaterialInstance *material;
        Mat4 world;
        float depth;
        int order;
        uint64_t key;
        gpu::PipelineHandle pipeline;
        uint32_t first = 0;
        uint32_t count = 1;
        bool bulk = false;
        // the placements of a static instancer: count of them from its buffer, at world * placement * local
        gpu::BufferHandle placements;
        Mat4 local;
        Vec4 up;
        // the largest scale of the placements
        float placementScale = 1;
        uint32_t drawOffset = 0;
        // the first of its matrices in the buffer of the frame
        uint32_t offset = 0;
    };
    // parentIdentity: parent is the identity, its products are skipped
    void cull(scene::Node &node, const Mat4 &parent, bool parentIdentity, const Frustum &frustum, bool inside, uint32_t state, Vec3 eye);
    void cullInstancer(scene::Instancer &node, const Mat4 &world, const Frustum &frustum, bool inside, Vec3 eye);
    void addItem(const scene::Drawable &d, const Mat4 &world, Vec3 eye);
    // the matrices bulk_[first, first + count) of one drawable; depthAt: a point for the sort of the transparent items
    void addBulk(const scene::Drawable &d, uint32_t first, uint32_t count, Vec3 depthAt, Vec3 eye);
    // depthOnly: the pipeline that writes only the depth (the pass of the decals)
    gpu::PipelineHandle pipelineFor(const MaterialInstance &mat, assets::Primitive primitive, bool placements = false, bool depthOnly = false);
    // decalDepth: only the decals, by the pipelines that write only their depth
    void drawItems(const std::vector<DrawItem> &items, bool decalDepth, const GpuMesh *&lastMesh, const MaterialInstance *&lastMaterial);
    void cullStatic(scene::Instancer &node, const Mat4 &world, Vec3 eye);
    bool createShaders();
    // the map of a part of the view: the world to its clip space, the sphere of the world that it covers, the side of a texel and the
    // depth of its box in the world, its casters in casters_
    struct Cascade {
        Mat4 viewProj;
        Sphere area;
        float texel = 0;
        float depth = 0;
        size_t firstCaster = 0;
        size_t casterCount = 0;
    };
    // the cascades of the view, size texels each; false: no shadow
    bool shadowViews(const Camera &camera, int size);
    void drawShadows();

    gpu::Device &device_;
    Environment env_;
    RenderOptions options_;
    gpu::RenderTargetHandle target_;
    RenderStats stats_;
    std::vector<Cascade> cascades_;
    // kept while it is frozen
    Mat4 cullViewProj_;
    Vec3 cullEye_;
    bool frozen_ = false;
    std::string error_;
    bool wireframe_ = false;
    gpu::ShaderHandle shader_;
    // the same shader without discard: a GPU that removes the hidden fragments (Apple, tilers) does it only without discard
    gpu::ShaderHandle opaqueShader_;
    // the shaders for the placements of the static instancers
    gpu::ShaderHandle placementShader_;
    gpu::ShaderHandle placementOpaqueShader_;
    // the Draw block of each item of placements, at the alignment of the uniform buffers
    std::vector<uint8_t> drawData_;
    gpu::BufferHandle drawUniforms_;
    size_t drawCapacity_ = 0;
    std::unordered_map<uint32_t, gpu::PipelineHandle> pipelines_;
    gpu::BufferHandle frameUniforms_;
    gpu::BufferHandle instanceBuffer_;
    size_t instanceCapacity_ = 0;
    std::vector<float> instanceData_;
    std::vector<DrawItem> opaque_;
    std::vector<DrawItem> transparent_;
    std::vector<DrawItem> casters_;
    // the matrices of the instances of the frame, by drawable
    std::vector<Mat4> bulk_;
    // the visible instances of an Instancer: their level and their matrix
    std::vector<std::pair<int, Mat4>> instanceScratch_;
    gpu::ShaderHandle shadowShader_;
    gpu::PipelineHandle shadowPipeline_;
    // the same for the placements of the static instancers, and for those cut out by the alpha of their texture
    gpu::ShaderHandle placementShadowShader_;
    gpu::PipelineHandle placementShadowPipeline_;
    gpu::ShaderHandle placementCutoutShadowShader_;
    gpu::PipelineHandle placementCutoutShadowPipeline_;
    gpu::RenderTargetHandle shadowMap_;
    // the side of a tile, the tiles of the map
    int shadowMapSize_ = 0;
    int shadowColumns_ = 0;
    int shadowRows_ = 0;
    // the matrix of each cascade, at the alignment of the uniform buffers
    gpu::BufferHandle shadowUniforms_;
    std::shared_ptr<MaterialInstance> defaultMaterial_;
    gpu::TextureHandle white_;
    uint32_t nextMaterialId_ = 1;
    std::vector<gpu::TextureHandle> ownedTextures_;
    // the mean color of the opaque texels of each uploaded texture, drawn in its place without textures
    std::shared_ptr<std::unordered_map<uint32_t, Vec4>> textureMeans_ = std::make_shared<std::unordered_map<uint32_t, Vec4>>();
    gpu::TextureHandle createImageTexture(const assets::Image &image, bool mipmaps);
};

} // namespace r4::render
