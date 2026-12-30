#include "r4/render/renderer.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>

namespace r4::render {
namespace {

// the uniform blocks (std140): the slots and layouts the shaders share
enum Slot : uint32_t {
    FRAME_SLOT = 0,
    DRAW_SLOT = 1,
    MATERIAL_SLOT = 2,
    CASCADE_SLOT = 3
};
// the matrices of the instances: a vertex stream read once per instance
constexpr uint32_t kInstanceStride = 64;

struct FrameBlock {
    float view[16];
    float projection[16];
    float viewProjection[16];
    float lightDirection[4]; // view space, towards the light
    float lightColor[4];
    float ambient[4];
    float fogColor[4];
    float fogParams[4];                         // start, end, enabled
    float options[4];                           // textures, lighting, flat shading, ramp by vertex
    float cascades[kMaxShadowCascades][16];     // world to the map of each cascade
    float cascadeParams[kMaxShadowCascades][4]; // normal offset (world), depth bias, depth of its box over the radius of its area
    float shadowParams[4];                      // cascades (0: no shadow), a texel of the map across and up, strength of the unlit
    float shadowParams2[4];                     // tiles of the map across and up
    float time[4];                              // seconds, the scale of the emission
    float envSky[4];                            // the environment of the PBR materials
    float envHorizon[4];
    float envGround[4];
    float worldUp[4]; // the up axis in view space
};

// for an item of placements: the matrices around the matrix of a placement, the up axis and the growth of the kept ones
struct DrawBlock {
    float world[16];
    float local[16];
    float up[4];
};

struct MaterialBlock {
    float diffuse[4];
    float ambient[4];
    float specular[4]; // w: shininess
    float emissive[4];
    float flags[4];  // texture, alpha cutoff (0: none), vertex colors, unlit
    float flags2[4]; // sphere map, palette mode (1 ramp, 2 lit by the ramp's intensity), ramp ambient, ramp light
    float flags3[4]; // receives the shadows, drawn over the face of the same depth, index atlas columns and rows
    float textureMean[4];
    float animation[4]; // frames, frames per second, out of the fog
    float pbr[4];       // metallic, roughness (< 0: not a PBR material), scale of the normal map (0: none), the texture modulates the emission (1)
    float pbr2[4];      // metallic-roughness texture (1: there), strength of the occlusion texture (0: none)
    float effect[4];    // uv scroll by second (u, v), distances of the fade (start, end)
    float effect2[4];   // multiply (1), texture blend (1), detail (1 add, 2 modulate), detail scale
};

// the matrix of a placement in the vertex shader, as Instancer::matrixOf, grown by drawUp.w
const char *kPlacementInputs = R"(layout(location = 4) in vec4 inPlace;
layout(location = 5) in vec2 inScale;
layout(std140) uniform Draw {
    mat4 drawWorld;
    mat4 drawLocal;
    vec4 drawUp;
};
mat4 placementModel() {
    vec3 u = drawUp.xyz;
    float c = cos(inPlace.w);
    float s = sin(inPlace.w);
    mat3 r = mat3(c) + (1.0 - c) * outerProduct(u, u) + s * mat3(0.0, u.z, -u.y, -u.z, 0.0, u.x, u.y, -u.x, 0.0);
    mat3 sc = mat3(inScale.x * drawUp.w) + (inScale.y - inScale.x) * drawUp.w * outerProduct(u, u);
    mat4 m = mat4(r * sc);
    m[3] = vec4(inPlace.xyz, 1.0);
    return drawWorld * m * drawLocal;
}
)";

const char *kVertexShader = R"(#version 330
layout(std140) uniform Frame {
    mat4 view;
    mat4 projection;
    mat4 viewProjection;
    vec4 lightDirection;
    vec4 lightColor;
    vec4 ambientLight;
    vec4 fogColor;
    vec4 fogParams;
    vec4 options;
    mat4 cascades[4];
    vec4 cascadeParams[4];
    vec4 shadowParams;
    vec4 shadowParams2;
    vec4 time;
    vec4 envSky;
    vec4 envHorizon;
    vec4 envGround;
    vec4 worldUp;
};
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV;
layout(location = 3) in vec4 inColor;
layout(location = 4) in vec4 inModel0;
layout(location = 5) in vec4 inModel1;
layout(location = 6) in vec4 inModel2;
layout(location = 7) in vec4 inModel3;
layout(std140) uniform Material {
    vec4 diffuse;
    vec4 ambient;
    vec4 specular;
    vec4 emissive;
    vec4 flags;
    vec4 flags2;
    vec4 flags3;
    vec4 textureMean;
    vec4 animation;
    vec4 pbr;
    vec4 pbr2;
    vec4 effect;
    vec4 effect2;
};
out vec3 vNormal;
out vec3 vPosition;
out vec2 vUV;
out vec4 vColor;
out float vRampIntensity;
out vec3 vWorld;
out vec3 vWorldNormal;
invariant gl_Position;
void main() {
    mat4 model = mat4(inModel0, inModel1, inModel2, inModel3);
    mat4 modelView = view * model;
    vec4 p = modelView * vec4(inPosition, 1.0);
    vWorld = vec3(0.0);
    vWorldNormal = vec3(0.0);
    if (shadowParams.x > 0.5) {
        vWorld = (model * vec4(inPosition, 1.0)).xyz;
        vWorldNormal = mat3(model) * inNormal;
    }
    vPosition = p.xyz;
    vNormal = transpose(inverse(mat3(modelView))) * inNormal;
    vUV = inUV;
    vColor = inColor;
    vRampIntensity = 1.0;
    if (dot(vNormal, vNormal) > 1e-12) {
        vRampIntensity = clamp(flags2.z + max(dot(normalize(vNormal), lightDirection.xyz), 0.0) * flags2.w, 0.0, 1.0);
    }
    gl_Position = projection * p;
}
)";

const char *kFragmentShader = R"(#version 330
layout(std140) uniform Frame {
    mat4 view;
    mat4 projection;
    mat4 viewProjection;
    vec4 lightDirection;
    vec4 lightColor;
    vec4 ambientLight;
    vec4 fogColor;
    vec4 fogParams;
    vec4 options;
    mat4 cascades[4];
    vec4 cascadeParams[4];
    vec4 shadowParams;
    vec4 shadowParams2;
    vec4 time;
    vec4 envSky;
    vec4 envHorizon;
    vec4 envGround;
    vec4 worldUp;
};
layout(std140) uniform Material {
    vec4 diffuse;
    vec4 ambient;
    vec4 specular;
    vec4 emissive;
    vec4 flags;
    vec4 flags2;
    vec4 flags3;
    vec4 textureMean;
    vec4 animation;
    vec4 pbr;
    vec4 pbr2;
    vec4 effect;
    vec4 effect2;
};
uniform sampler2D diffuseMap;
uniform sampler2DShadow shadowMap;
uniform sampler2D indexMap;
uniform sampler2D emissiveMap;
uniform sampler2D normalMap;
uniform sampler2D metallicRoughnessMap;
uniform sampler2D occlusionMap;
uniform sampler2D detailMap;
in vec3 vWorld;
in vec3 vWorldNormal;
in vec3 vNormal;
in vec3 vPosition;
in vec2 vUV;
in vec4 vColor;
in float vRampIntensity;
out vec4 fragColor;
vec3 faceDirection;
vec3 seenNormal() {
    if (options.z > 0.5 && dot(faceDirection, faceDirection) > 0.0) {
        return normalize(faceDirection);
    }
    vec3 n = normalize(vNormal);
    // the normal of the vertices turned to the eye when it clearly faces away; a normal along the face (a lattice of quads with
    // the normals up) keeps its way, else its sign would change from a pixel to the next
    if (dot(faceDirection, faceDirection) > 0.0 && dot(n, normalize(faceDirection)) < -0.05) {
        n = -n;
    }
    return n;
}
// the light at p (0..1) in the map of a cascade; its texels only, not those of the next tile
float cascadeLight(int i, vec3 p) {
    vec2 tiles = shadowParams2.xy;
    vec2 tile = vec2(float(i % int(tiles.x)), float(i / int(tiles.x)));
    vec2 texel = shadowParams.yz;
    vec2 lo = tile / tiles + 0.5 * texel;
    vec2 hi = (tile + 1.0) / tiles - 0.5 * texel;
    vec2 at = (tile + p.xy) / tiles;
    float s = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            s += textureLod(shadowMap, vec3(clamp(at + vec2(x, y) * texel, lo, hi), p.z), 0.0);
        }
    }
    return s / 9.0;
}
// the first cascade that holds the point; at the end of its area, more and more of the next one; lit after the last one
float shadowFactor() {
    int count = int(shadowParams.x + 0.5);
    if (count == 0 || flags3.x < 0.5) {
        return 1.0;
    }
    vec3 n = dot(vWorldNormal, vWorldNormal) > 1e-12 ? normalize(vWorldNormal) : vec3(0.0);
    float s = 0.0;
    float left = 1.0;
    for (int i = 0; i < count && left > 0.001; i++) {
        vec4 params = cascadeParams[i];
        vec3 p = (cascades[i] * vec4(vWorld + n * params.x, 1.0)).xyz;
        // from the center of the area to its end: 0 to 1, across and away from the light
        float e = max(max(abs(p.x), abs(p.y)), 1.0 - (1.0 - p.z) * 0.5 * params.z);
        if (e >= 1.0 || p.z < -1.0) {
            continue;
        }
        float w = 1.0 - smoothstep(0.85, 1.0, e);
        p = p * 0.5 + 0.5;
        s += left * w * cascadeLight(i, vec3(p.xy, p.z - params.y));
        left *= 1.0 - w;
    }
    return s + left;
}
vec3 rampShade(int index, float intensity) {
    float t = intensity * 31.0;
    int k = int(min(floor(t), 30.0));
    return mix(texelFetch(diffuseMap, ivec2(index, k), 0).rgb, texelFetch(diffuseMap, ivec2(index, k + 1), 0).rgb, t - float(k));
}
vec4 shadedIndexTexel(ivec2 p, ivec2 origin, ivec2 size, float intensity) {
    vec4 t = texelFetch(indexMap, origin + clamp(p, ivec2(0), size - 1), 0);
    return vec4(rampShade(int(t.r * 255.0 + 0.5), intensity) * t.a, t.a);
}
vec4 shadedIndexTexture(vec2 uv, float intensity) {
    ivec2 size = textureSize(indexMap, 0);
    ivec2 origin = ivec2(0);
    if (flags3.z > 0.5) {
        ivec2 grid = ivec2(int(flags3.z + 0.5), int(flags3.w + 0.5));
        int cell = int(vColor.g * 255.0 + 0.5) + 256 * int(vColor.b * 255.0 + 0.5);
        origin = ivec2(cell % grid.x, cell / grid.x) * (size / grid);
        int log2Size = int(vColor.a * 255.0 + 0.5);
        size = ivec2(1 << (log2Size & 15), 1 << (log2Size >> 4));
    }
    vec2 st = uv * vec2(size) - 0.5;
    ivec2 p = ivec2(floor(st));
    vec2 f = st - floor(st);
    vec4 a = mix(shadedIndexTexel(p, origin, size, intensity), shadedIndexTexel(p + ivec2(1, 0), origin, size, intensity), f.x);
    vec4 b = mix(shadedIndexTexel(p + ivec2(0, 1), origin, size, intensity), shadedIndexTexel(p + ivec2(1, 1), origin, size, intensity), f.x);
    vec4 c = mix(a, b, f.y);
    if (c.a <= 0.0) {
        return vec4(0.0);
    }
    return vec4(c.rgb / c.a, c.a);
}
float rampIntensity(float shadow) {
    vec3 n = seenNormal();
    float intensity = clamp(flags2.z + max(dot(n, lightDirection.xyz), 0.0) * flags2.w * shadow, 0.0, 1.0);
    bool back = dot(faceDirection, faceDirection) > 0.0 && dot(vNormal, faceDirection) < 0.0;
    if (options.w > 0.5 && options.z < 0.5 && !back) {
        intensity = flags2.z + (vRampIntensity - flags2.z) * shadow;
    }
    return intensity;
}
// the normal n bent by the normal map, in the tangent space made from the derivatives of the position and of the texture
// coordinates (the cotangent frame of Schuler): no tangent in the vertices
vec3 mappedNormal(vec3 n, vec2 uv) {
    vec3 dp1 = dFdx(vPosition);
    vec3 dp2 = dFdy(vPosition);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, n);
    vec3 dp1perp = cross(n, dp1);
    vec3 t = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 b = dp2perp * duv1.y + dp1perp * duv2.y;
    float len = max(dot(t, t), dot(b, b));
    if (len < 1e-20) {
        return n;
    }
    float k = inversesqrt(len);
    vec3 m = texture(normalMap, uv).xyz * 2.0 - 1.0;
    m.xy *= pbr.z;
    // the signs of the axes: those that light a map of a bump as the real bump, from all the sides
    // (tests/data/bump.gltf, a mapped quad beside a real hemisphere)
    vec3 bent = mat3(-t * k, -b * k, n) * m;
    return dot(bent, bent) > 1e-12 ? normalize(bent) : n;
}
// the sky, the horizon and the ground in the direction r (view space), blurred by the roughness
vec3 environment(vec3 r, float rough) {
    float up = dot(r, worldUp.xyz);
    vec3 sky = mix(envHorizon.rgb, envSky.rgb, smoothstep(0.0, 0.5 + rough, up));
    vec3 ground = mix(envGround.rgb * 1.6, envGround.rgb, smoothstep(0.0, 0.3 + rough, -up));
    // the horizon: sharp for a mirror, wider with the roughness
    float w = 0.01 + 0.6 * rough;
    vec3 c = mix(ground, sky, smoothstep(-w, w, up));
    vec3 mean = (envSky.rgb + 2.0 * envHorizon.rgb + envGround.rgb) * 0.25;
    return mix(c, mean, rough);
}
vec3 fogged(vec3 color) {
    if (fogParams.z > 0.5 && animation.z < 0.5) {
        float f = clamp((length(vPosition) - fogParams.x) / max(fogParams.y - fogParams.x, 1e-6), 0.0, 1.0);
        color = mix(color, fogColor.rgb, f);
    }
    return color;
}
void main() {
    faceDirection = cross(dFdx(vPosition), dFdy(vPosition));
    float shadow = shadowFactor();
    vec4 base = diffuse;
    vec2 uv = vUV + time.x * effect.xy;
    if (flags2.x > 0.5) {
        vec3 u = normalize(vPosition);
        vec3 n = seenNormal();
        vec3 r = reflect(u, n);
        float m = 2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0));
        uv = r.xy / m + 0.5;
    }
    if (animation.x > 1.5) {
        float frame = mod(floor(time.x * animation.y), animation.x);
        float halfTexel = 0.5 / float(textureSize(diffuseMap, 0).y);
        float bottom = (animation.x - 1.0 - frame) / animation.x;
        uv.y = clamp(bottom + clamp(uv.y, 0.0, 1.0) / animation.x, bottom + halfTexel, bottom + 1.0 / animation.x - halfTexel);
    }
    bool lit = options.y > 0.5 && dot(vNormal, vNormal) > 1e-12;
    if (flags2.y > 2.5) {
        if (options.x < 0.5) {
            discard;
        }
        float intensity = 1.0;
        if (flags.z > 0.5) {
            intensity = vColor.r;
        } else if (lit) {
            intensity = rampIntensity(shadow);
        }
        base = shadedIndexTexture(uv, intensity);
        if (flags.z > 0.5 && options.y > 0.5) {
            base.rgb *= mix(1.0, shadow, shadowParams.w);
        }
        if (flags.y > 0.0 && base.a < flags.y) {
            discard;
        }
        fragColor = vec4(fogged(base.rgb), base.a);
        return;
    }
    if (flags2.y > 0.5 && lit) {
        float intensity = rampIntensity(shadow);
        if (flags2.y < 1.5) {
            base = vec4(rampShade(int(vColor.r * 255.0 + 0.5), intensity), diffuse.a);
        } else {
            if (options.x > 0.5) {
                base *= texture(diffuseMap, uv);
            } else if (flags3.y > 0.5) {
                discard;
            } else {
                base *= textureMean;
            }
            if (flags.y > 0.0 && base.a < flags.y) {
                discard;
            }
            base.rgb *= intensity;
        }
        fragColor = vec4(fogged(base.rgb), base.a);
        return;
    }
    if (flags.z > 0.5) {
        base *= vColor;
    }
    vec3 texel = vec3(1.0);
    if (flags.x > 0.5) {
        vec4 t = options.x > 0.5 ? texture(diffuseMap, uv) : textureMean;
        texel = effect2.y > 0.5 ? vec3(1.0) : t.rgb;
        if (effect2.y > 0.5) {
            base = vec4(mix(base.rgb, vec3(1.0), t.r), base.a * t.a);
        } else {
            base *= t;
        }
        if (effect2.z > 0.5 && options.x > 0.5) {
            // the detail comes in from 1 to 16 pixels a texel
            vec2 st = uv * vec2(textureSize(diffuseMap, 0));
            float lod = 0.5 * log2(max(max(dot(dFdx(st), dFdx(st)), dot(dFdy(st), dFdy(st))), 1e-12));
            float f = clamp(-lod / 4.0, 0.0, 1.0);
            vec3 d = texture(detailMap, uv * effect2.w).rgb;
            base.rgb = effect2.z < 1.5 ? clamp(base.rgb + f * (d - 0.5), 0.0, 1.0) : base.rgb * mix(vec3(1.0), 2.0 * d, f);
        }
    }
    if (flags.y > 0.0 && base.a < flags.y) {
        discard;
    }
    vec3 color;
    if (flags.w > 0.5 || options.y < 0.5 || dot(vNormal, vNormal) < 1e-12) {
        color = base.rgb;
        if (flags.w > 0.5 && options.y > 0.5) {
            color *= mix(1.0, shadow, shadowParams.w);
        }
    } else {
        vec3 n = seenNormal();
        if (pbr.z != 0.0 && options.x > 0.5 && options.z < 0.5) {
            n = mappedNormal(n, uv);
        }
        vec3 l = lightDirection.xyz;
        vec3 v = normalize(-vPosition);
        vec3 glow = emissive.rgb * texture(emissiveMap, uv).rgb * (pbr.w > 0.5 ? texel : vec3(1.0)) * time.y;
        float nl = max(dot(n, l), 0.0) * shadow;
        float spec = 0.0;
        if (nl > 0.0 && specular.w > 0.0) {
            spec = pow(max(dot(n, normalize(l + v)), 0.0), specular.w);
        }
        if (pbr.y < 0.0) {
            color = glow + base.rgb * (ambient.rgb * ambientLight.rgb + lightColor.rgb * nl) + specular.rgb * lightColor.rgb * spec;
        } else {
            // a metal has no diffuse light; all reflect the environment more at a grazing angle (Schlick)
            float metal = pbr.x;
            float rough = pbr.y;
            if (pbr2.x > 0.5) {
                vec3 mr = texture(metallicRoughnessMap, uv).rgb;
                rough *= mr.g;
                metal *= mr.b;
            }
            rough = clamp(rough, 0.0, 1.0);
            float occlusion = 1.0 + pbr2.y * (texture(occlusionMap, uv).r - 1.0);
            float shininess = min(2.0 / pow(max(rough, 0.05), 4.0) - 2.0, 256.0);
            spec = nl > 0.0 ? pow(max(dot(n, normalize(l + v)), 0.0), shininess) : 0.0;
            vec3 f0 = mix(vec3(0.04), base.rgb, metal);
            float grazing = pow(1.0 - max(dot(n, v), 0.0), 5.0);
            vec3 fresnel = f0 + (vec3(1.0) - f0) * grazing * (1.0 - rough);
            vec3 reflected = environment(reflect(-v, n), rough) * fresnel * occlusion;
            vec3 diffuseLight = base.rgb * (1.0 - metal) * (ambient.rgb * ambientLight.rgb * occlusion + lightColor.rgb * nl);
            color = glow + diffuseLight + reflected + f0 * lightColor.rgb * spec;
            // a glass shows its reflection: it is less transparent where it reflects more
            base.a = mix(base.a, 1.0, max(fresnel.r, max(fresnel.g, fresnel.b)));
        }
    }
    float fade = effect.w > effect.z ? 1.0 - clamp((length(vPosition) - effect.z) / (effect.w - effect.z), 0.0, 1.0) : 1.0;
    if (effect2.x > 0.5) {
        // multiply: 2 x the color x the destination; toward the neutral grey with the alpha, the fade and the fog
        float f = fogParams.z > 0.5 && animation.z < 0.5 ? clamp((length(vPosition) - fogParams.x) / max(fogParams.y - fogParams.x, 1e-6), 0.0, 1.0) : 0.0;
        fragColor = vec4(mix(vec3(0.5), color, clamp(base.a * fade * (1.0 - f), 0.0, 1.0)), 1.0);
        return;
    }
    fragColor = vec4(fogged(color), base.a * fade);
}
)";

// the depth from the light
const char *kShadowVertex = R"(#version 330
layout(std140) uniform Cascade {
    mat4 lightViewProj;
};
layout(location = 0) in vec3 inPosition;
layout(location = 4) in vec4 inModel0;
layout(location = 5) in vec4 inModel1;
layout(location = 6) in vec4 inModel2;
layout(location = 7) in vec4 inModel3;
void main() {
    gl_Position = lightViewProj * mat4(inModel0, inModel1, inModel2, inModel3) * vec4(inPosition, 1.0);
}
)";
const char *kShadowFragment = R"(#version 330
void main() {}
)";
// the depth of the placements of a static instancer, cut out by the alpha of the texture
const char *kCutoutShadowFragment = R"(#version 330
layout(std140) uniform Material {
    vec4 diffuse;
    vec4 ambient;
    vec4 specular;
    vec4 emissive;
    vec4 flags;
};
uniform sampler2D diffuseMap;
in vec2 vUV;
in float vAlpha;
void main() {
    float alpha = diffuse.a;
    if (flags.z > 0.5) {
        alpha *= vAlpha;
    }
    if (flags.x > 0.5) {
        alpha *= texture(diffuseMap, vUV).a;
    }
    if (alpha < flags.y) {
        discard;
    }
}
)";

void copyMat(float *dst, const Mat4 &m) {
    std::memcpy(dst, dataOf(m), 64);
}
Vec4 meanColor(const assets::Image &image) {
    double sum[3] = {0, 0, 0};
    size_t count = 0;
    const int n = image.channels;
    for (size_t i = 0; i + n <= image.pixels.size(); i += n) {
        const uint8_t *p = &image.pixels[i];
        bool opaque = n == 2 ? p[1] >= 128 : (n == 4 ? p[3] >= 128 : true);
        if (!opaque) {
            continue;
        }
        for (int c = 0; c < 3; c++) {
            sum[c] += n >= 3 ? p[c] : p[0];
        }
        count++;
    }
    if (count == 0) {
        return {1, 1, 1, 1};
    }
    return {(float)(sum[0] / count / 255), (float)(sum[1] / count / 255), (float)(sum[2] / count / 255), 1};
}

void copyVec(float *dst, Vec3 v, float w) {
    dst[0] = v.x;
    dst[1] = v.y;
    dst[2] = v.z;
    dst[3] = w;
}

// the vertex shader with the matrix of a placement instead of the stream of matrices
std::string placementVertexShader() {
    std::string v = kVertexShader;
    const std::string inputs = "layout(location = 4) in vec4 inModel0;\nlayout(location = 5) in vec4 inModel1;\nlayout(location = 6) in vec4 inModel2;\nlayout(location = 7) in vec4 inModel3;\n";
    v.replace(v.find(inputs), inputs.size(), kPlacementInputs);
    const std::string model = "mat4 model = mat4(inModel0, inModel1, inModel2, inModel3);";
    v.replace(v.find(model), model.size(), "mat4 model = placementModel();");
    return v;
}

std::string placementShadowVertexShader(bool cutout) {
    std::string v = R"(#version 330
layout(std140) uniform Cascade {
    mat4 lightViewProj;
};
layout(location = 0) in vec3 inPosition;
)";
    if (cutout) {
        v += "layout(location = 2) in vec2 inUV;\nlayout(location = 3) in vec4 inColor;\nout vec2 vUV;\nout float vAlpha;\n";
    }
    v += kPlacementInputs;
    v += "void main() {\n    gl_Position = lightViewProj * placementModel() * vec4(inPosition, 1.0);\n";
    if (cutout) {
        v += "    vUV = inUV;\n    vAlpha = inColor.a;\n";
    }
    return v + "}\n";
}

// the material cuts its faces by the alpha of its texture (a palette index texture is left whole)
bool cutsOut(const MaterialInstance &m) {
    return (m.params.alpha == assets::AlphaMode::MASK || m.params.alphaTest > 0) && !m.indexTexture;
}

gpu::VertexLayout vertexLayout() {
    gpu::VertexStream s;
    s.stride = sizeof(assets::Vertex);
    s.attribs = {
        {0, 3, gpu::AttribType::FLOAT, false, (uint32_t)offsetof(assets::Vertex, position)},
        {1, 3, gpu::AttribType::FLOAT, false, (uint32_t)offsetof(assets::Vertex, normal)},
        {2, 2, gpu::AttribType::FLOAT, false, (uint32_t)offsetof(assets::Vertex, uv)},
        {3, 4, gpu::AttribType::UBYTE, true, (uint32_t)offsetof(assets::Vertex, color)},
    };
    gpu::VertexStream inst;
    inst.stride = kInstanceStride;
    inst.perInstance = true;
    for (uint32_t c = 0; c < 4; c++) {
        inst.attribs.push_back({4 + c, 4, gpu::AttribType::FLOAT, false, 16 * c});
    }
    gpu::VertexLayout l;
    l.streams.push_back(s);
    l.streams.push_back(inst);
    return l;
}

// the placements of a static instancer as the second stream: position and heading, scale and scale along the up axis
gpu::VertexLayout placementLayout() {
    static_assert(sizeof(scene::Placement) == 24, "the placements go to the GPU as they are");
    gpu::VertexLayout l = vertexLayout();
    gpu::VertexStream inst;
    inst.stride = sizeof(scene::Placement);
    inst.perInstance = true;
    inst.attribs.push_back({4, 4, gpu::AttribType::FLOAT, false, 0});
    inst.attribs.push_back({5, 2, gpu::AttribType::FLOAT, false, 16});
    l.streams[1] = inst;
    return l;
}

// the mean of the cosines between the normals and the directions to the center of the bounds is over 0.5: the faces look
// at the center, as those of a sky dome. An object, its normals outward, gives below 0; a flat ground about 0.
bool facesInward(const assets::Mesh &mesh) {
    if (mesh.primitive != assets::Primitive::TRIANGLES || mesh.vertices.empty() || mesh.bounds.empty()) {
        return false;
    }
    const Vec3 center = (mesh.bounds.min + mesh.bounds.max) * 0.5f;
    double sum = 0;
    size_t count = 0;
    for (const assets::Vertex &v : mesh.vertices) {
        const Vec3 toCenter = center - v.position;
        const float d = length(toCenter);
        const float n = length(v.normal);
        if (d > 1e-6f && n > 1e-6f) {
            sum += dot(v.normal, toCenter) / (d * n);
            count++;
        }
    }
    return count > 0 && sum / (double)count > 0.5;
}

// the opaque items are drawn by layer: the bases (0), then the decals by their level
int decalLayer(const MaterialInstance &m) {
    return m.params.decal && !m.params.depthEqual ? std::clamp(m.params.decalLevel, 1, 7) : 0;
}

} // namespace

ModelTextures::ModelTextures(gpu::Device &device, std::shared_ptr<std::unordered_map<uint32_t, Vec4>> means) : device(device), means(std::move(means)) {
}

ModelTextures::~ModelTextures() {
    for (gpu::TextureHandle t : textures) {
        if (t) {
            means->erase(t.id);
            device.destroyTexture(t);
        }
    }
}

Renderer::Renderer(gpu::Device &device) : device_(device) {
    createShaders();
    frameUniforms_ = device_.createBuffer(gpu::BufferUsage::UNIFORM, nullptr, sizeof(FrameBlock), true);
    uint8_t white[4] = {255, 255, 255, 255};
    gpu::TextureDesc td;
    td.width = td.height = 1;
    td.mipmaps = false;
    white_ = device_.createTexture(td, white);
    ownedTextures_.push_back(white_);
    defaultMaterial_ = createMaterial(assets::Material{});
}

Renderer::~Renderer() {
    defaultMaterial_.reset();
    for (auto &[key, p] : pipelines_) {
        device_.destroyPipeline(p);
    }
    for (gpu::TextureHandle t : ownedTextures_) {
        device_.destroyTexture(t);
    }
    device_.destroyBuffer(frameUniforms_);
    device_.destroyBuffer(instanceBuffer_);
    device_.destroyShader(shader_);
    device_.destroyShader(opaqueShader_);
    device_.destroyShader(placementShader_);
    device_.destroyShader(placementOpaqueShader_);
    device_.destroyBuffer(drawUniforms_);
    device_.destroyPipeline(shadowPipeline_);
    device_.destroyShader(shadowShader_);
    device_.destroyPipeline(placementShadowPipeline_);
    device_.destroyShader(placementShadowShader_);
    device_.destroyPipeline(placementCutoutShadowPipeline_);
    device_.destroyShader(placementCutoutShadowShader_);
    device_.destroyRenderTarget(shadowMap_);
    device_.destroyBuffer(shadowUniforms_);
}

bool Renderer::createShaders() {
    gpu::ShaderDesc d;
    d.vertex = kVertexShader;
    d.fragment = kFragmentShader;
    d.uniformBlocks = {{"Frame", FRAME_SLOT}, {"Material", MATERIAL_SLOT}};
    d.samplers = {{"diffuseMap", 0}, {"shadowMap", 1}, {"indexMap", 2}, {"emissiveMap", 3}, {"normalMap", 4}, {"metallicRoughnessMap", 5}, {"occlusionMap", 6}, {"detailMap", 7}};
    d.debugName = "phong";
    shader_ = device_.createShader(d);
    if (!shader_) {
        error_ = device_.lastError();
        return false;
    }
    std::string opaque = kFragmentShader;
    for (size_t at = opaque.find("discard;"); at != std::string::npos; at = opaque.find("discard;", at)) {
        opaque.replace(at, 8, ";");
    }
    d.fragment = opaque;
    d.debugName = "phong without discard";
    opaqueShader_ = device_.createShader(d);
    gpu::ShaderDesc pd = d;
    pd.vertex = placementVertexShader();
    pd.uniformBlocks.push_back({"Draw", DRAW_SLOT});
    pd.debugName = "placements without discard";
    placementOpaqueShader_ = device_.createShader(pd);
    pd.fragment = kFragmentShader;
    pd.debugName = "placements";
    placementShader_ = device_.createShader(pd);
    gpu::ShaderDesc sd;
    sd.vertex = kShadowVertex;
    sd.fragment = kShadowFragment;
    sd.uniformBlocks = {{"Cascade", CASCADE_SLOT}};
    sd.debugName = "shadow";
    shadowShader_ = device_.createShader(sd);
    if (shadowShader_) {
        gpu::PipelineDesc sp;
        sp.shader = shadowShader_;
        sp.layout = vertexLayout();
        sp.cull = gpu::CullMode::NONE;
        sp.polygonOffsetFactor = 2;
        sp.polygonOffsetUnits = 4;
        shadowPipeline_ = device_.createPipeline(sp);
        sp.layout = placementLayout();
        sd.vertex = placementShadowVertexShader(false);
        sd.uniformBlocks.push_back({"Draw", DRAW_SLOT});
        sd.debugName = "shadow of the placements";
        placementShadowShader_ = device_.createShader(sd);
        if (placementShadowShader_) {
            sp.shader = placementShadowShader_;
            placementShadowPipeline_ = device_.createPipeline(sp);
        }
        sd.vertex = placementShadowVertexShader(true);
        sd.fragment = kCutoutShadowFragment;
        sd.uniformBlocks.push_back({"Material", MATERIAL_SLOT});
        sd.samplers = {{"diffuseMap", 0}};
        sd.debugName = "shadow of the cut out placements";
        placementCutoutShadowShader_ = device_.createShader(sd);
        if (placementCutoutShadowShader_) {
            sp.shader = placementCutoutShadowShader_;
            placementCutoutShadowPipeline_ = device_.createPipeline(sp);
        }
        if (!placementShadowPipeline_ || !placementCutoutShadowPipeline_) {
            error_ = device_.lastError();
        }
    }
    if (!shadowPipeline_) {
        error_ = device_.lastError();
    }
    return true;
}

gpu::PipelineHandle Renderer::pipelineFor(const MaterialInstance &mat, assets::Primitive primitive, bool placements, bool depthOnly) {
    const assets::Material &m = mat.params;
    // the discards of the shader: the alpha test, and the layers on a face that are not drawn without textures
    const bool discards = m.alpha == assets::AlphaMode::MASK || m.alphaTest > 0 || m.depthEqual || mat.indexTexture || !opaqueShader_;
    bool blend = m.alpha == assets::AlphaMode::BLEND;
    bool additive = m.alpha == assets::AlphaMode::ADDITIVE;
    bool multiply = m.alpha == assets::AlphaMode::MULTIPLY;
    uint32_t key = (blend ? 1u : 0u) | (additive ? 32u : 0u) | (multiply ? 1u << 19 : 0u) | (m.depthEqual ? 64u : 0u) | (m.blendDepthWrite ? 128u : 0u) | (m.doubleSided ? 2u : 0u) | (wireframe_ ? 4u : 0u) | (m.depthWrite ? 0u : 8u) | (m.decal ? 16u : 0u) | (m.decal ? (uint32_t)std::clamp(m.decalLevel, 1, 7) << 20 : 0u) | (uint32_t)primitive << 8 | (m.depthTest ? 0u : 1u << 16) | (discards ? 1u << 17 : 0u) | (placements ? 1u << 18 : 0u) | (depthOnly ? 1u << 23 : 0u);
    auto it = pipelines_.find(key);
    if (it != pipelines_.end()) {
        return it->second;
    }
    gpu::PipelineDesc d;
    d.shader = placements ? (discards ? placementShader_ : placementOpaqueShader_) : discards ? shader_ : opaqueShader_;
    d.layout = placements ? placementLayout() : vertexLayout();
    d.primitive = primitive == assets::Primitive::LINES ? gpu::Primitive::LINES : primitive == assets::Primitive::POINTS ? gpu::Primitive::POINTS : gpu::Primitive::TRIANGLES;
    bool tris = primitive == assets::Primitive::TRIANGLES;
    d.cull = m.doubleSided || wireframe_ || !tris ? gpu::CullMode::NONE : gpu::CullMode::BACK;
    d.blend = blend ? gpu::BlendMode::ALPHA : additive ? gpu::BlendMode::ADDITIVE : multiply ? gpu::BlendMode::MODULATE : gpu::BlendMode::NONE;
    // a decal does not write the depth: its base did; the decals over one base are drawn in order (decalLevel, then the sort)
    // and the last one is seen, as the layers of Performer, instead of fighting at the same depth
    d.depthWrite = (!blend || m.blendDepthWrite) && !multiply && m.depthWrite && !(m.decal && !m.depthEqual);
    if (m.depthEqual) {
        d.depthCompare = gpu::CompareOp::EQUAL;
    }
    if (!m.depthTest) {
        d.depthCompare = gpu::CompareOp::ALWAYS;
    }
    d.wireframe = wireframe_ && tris;
    if (depthOnly) {
        d.blend = gpu::BlendMode::NONE;
        d.colorWrite = false;
        d.depthWrite = true;
    }
    if (m.decal && !m.depthEqual) {
        // each level over the one under it
        const float level = (float)std::clamp(m.decalLevel, 1, 7);
        d.polygonOffsetFactor = -level;
        d.polygonOffsetUnits = -4 * level;
    }
    gpu::PipelineHandle p = device_.createPipeline(d);
    pipelines_[key] = p;
    return p;
}

gpu::TextureHandle Renderer::uploadImage(const assets::Image &image, bool mipmaps) {
    gpu::TextureHandle t = createImageTexture(image, mipmaps);
    if (t) {
        ownedTextures_.push_back(t);
    }
    return t;
}

gpu::TextureHandle Renderer::createImageTexture(const assets::Image &image, bool mipmaps) {
    if (!image.valid()) {
        return {};
    }
    gpu::TextureDesc d;
    d.width = image.width;
    d.height = image.height;
    d.mipmaps = mipmaps;
    d.wrapS = image.clampS ? gpu::Wrap::CLAMP : gpu::Wrap::REPEAT;
    d.wrapT = image.clampT ? gpu::Wrap::CLAMP : gpu::Wrap::REPEAT;
    d.anisotropy = options_.anisotropy;
    d.magFilter = image.nearestMag ? gpu::Filter::NEAREST : gpu::Filter::LINEAR;
    d.minFilter = image.nearestMin ? gpu::Filter::NEAREST : gpu::Filter::LINEAR;
    std::vector<uint8_t> rgba;
    const void *pixels = image.pixels.data();
    switch (image.channels) {
    case 3:
        d.format = gpu::TextureFormat::RGB8;
        break;
    case 4:
        d.format = gpu::TextureFormat::RGBA8;
        break;
    default: {
        size_t n = (size_t)image.width * image.height;
        rgba.resize(n * 4);
        for (size_t i = 0; i < n; i++) {
            uint8_t g = image.pixels[i * image.channels];
            rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = g;
            rgba[i * 4 + 3] = image.channels == 2 ? image.pixels[i * 2 + 1] : 255;
        }
        pixels = rgba.data();
        d.format = gpu::TextureFormat::RGBA8;
    }
    }
    gpu::TextureHandle t = device_.createTexture(d, pixels);
    if (t) {
        (*textureMeans_)[t.id] = meanColor(image);
    }
    return t;
}

std::shared_ptr<GpuMesh> Renderer::uploadMesh(const assets::Mesh &mesh) {
    gpu::Device *dev = &device_;
    auto m = std::shared_ptr<GpuMesh>(new GpuMesh, [dev](GpuMesh *p) {
        dev->destroyBuffer(p->vertices);
        dev->destroyBuffer(p->indices);
        delete p;
    });
    m->name = mesh.name;
    m->vertices = device_.createBuffer(gpu::BufferUsage::VERTEX, mesh.vertices.data(), mesh.vertices.size() * sizeof(assets::Vertex), false);
    m->indices = device_.createBuffer(gpu::BufferUsage::INDEX, mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t), false);
    m->indexCount = (uint32_t)mesh.indices.size();
    m->primitive = mesh.primitive;
    Box b = mesh.bounds;
    if (b.empty()) {
        for (const assets::Vertex &v : mesh.vertices) {
            b.extend(v.position);
        }
    }
    m->bounds = sphereOf(b);
    m->box = b;
    m->inward = facesInward(mesh);
    if (options_.isectTriangles) {
        m->triangles = scene::TriangleSet::fromMesh(mesh);
    }
    return m;
}

std::shared_ptr<MaterialInstance> Renderer::createMaterial(const assets::Material &p, gpu::TextureHandle texture, gpu::TextureHandle indexTexture, const MaterialTextures &more) {
    gpu::Device *dev = &device_;
    auto m = std::shared_ptr<MaterialInstance>(new MaterialInstance, [dev](MaterialInstance *mi) {
        dev->destroyBuffer(mi->uniforms);
        delete mi;
    });
    m->params = p;
    m->texture = texture;
    m->indexTexture = indexTexture;
    m->emissiveTexture = more.emissive;
    m->normalTexture = more.normal;
    m->metallicRoughnessTexture = more.metallicRoughness;
    m->occlusionTexture = more.occlusion;
    m->detailTexture = more.detail;
    m->id = nextMaterialId_++;
    MaterialBlock b{};
    b.diffuse[0] = p.diffuse.x;
    b.diffuse[1] = p.diffuse.y;
    b.diffuse[2] = p.diffuse.z;
    b.diffuse[3] = p.diffuse.w;
    copyVec(b.ambient, p.ambient, 1);
    copyVec(b.specular, p.specular, p.specular.x + p.specular.y + p.specular.z > 0 ? p.shininess : 0);
    copyVec(b.emissive, p.emissive, 1);
    b.flags[0] = texture ? 1.0f : 0.0f;
    b.flags[1] = p.alpha == assets::AlphaMode::MASK ? p.alphaCutoff : p.alphaTest;
    b.flags[2] = p.vertexColors ? 1.0f : 0.0f;
    b.flags[3] = p.shading == assets::Shading::UNLIT ? 1.0f : 0.0f;
    b.flags2[0] = p.sphereMap ? 1.0f : 0.0f;
    if (p.shading == assets::Shading::PALETTE_RAMP && texture) {
        b.flags2[1] = indexTexture ? 3.0f : (p.rampTextured ? 2.0f : 1.0f);
        b.flags2[2] = p.rampAmbient;
        b.flags2[3] = p.rampLight;
    }
    b.flags3[0] = p.receiveShadows ? 1.0f : 0.0f;
    b.flags3[1] = p.depthEqual ? 1.0f : 0.0f;
    b.flags3[2] = (float)p.indexAtlasColumns;
    b.flags3[3] = (float)p.indexAtlasRows;
    Vec4 mean{1, 1, 1, 1};
    auto it = texture ? textureMeans_->find(texture.id) : textureMeans_->end();
    if (it != textureMeans_->end()) {
        mean = it->second;
    }
    copyVec(b.textureMean, Vec3{mean.x, mean.y, mean.z}, mean.w);
    b.animation[0] = (float)std::max(1, p.frames);
    b.animation[1] = p.framesPerSecond;
    b.animation[2] = p.fog ? 0.0f : 1.0f;
    b.pbr[0] = p.metallic;
    b.pbr[1] = p.roughness;
    b.pbr[2] = more.normal ? p.normalScale : 0.0f;
    b.pbr[3] = p.textureModulatesEmission ? 1.0f : 0.0f;
    b.pbr2[0] = more.metallicRoughness ? 1.0f : 0.0f;
    b.pbr2[1] = more.occlusion ? p.occlusionStrength : 0.0f;
    b.effect[0] = p.uvScroll.x;
    b.effect[1] = p.uvScroll.y;
    b.effect[2] = p.fadeStart;
    b.effect[3] = p.fadeEnd;
    b.effect2[0] = p.alpha == assets::AlphaMode::MULTIPLY ? 1.0f : 0.0f;
    b.effect2[1] = p.textureBlend ? 1.0f : 0.0f;
    b.effect2[2] = more.detail ? (p.detailModulate ? 2.0f : 1.0f) : 0.0f;
    b.effect2[3] = p.detailScale;
    m->uniforms = device_.createBuffer(gpu::BufferUsage::UNIFORM, &b, sizeof b, false);
    return m;
}

scene::NodePtr Renderer::upload(const assets::Model &model, std::vector<scene::NodePtr> *out) {
    auto modelTextures = std::make_shared<ModelTextures>(device_, textureMeans_);
    std::vector<gpu::TextureHandle> &textures = modelTextures->textures;
    textures.resize(model.images.size());
    for (size_t i = 0; i < model.images.size(); i++) {
        textures[i] = createImageTexture(model.images[i], model.images[i].mipmaps);
    }
    std::vector<std::shared_ptr<MaterialInstance>> materials;
    for (const assets::Material &m : model.materials) {
        gpu::TextureHandle texture = m.diffuseImage >= 0 && m.diffuseImage < (int)textures.size() ? textures[m.diffuseImage] : gpu::TextureHandle{};
        gpu::TextureHandle indexTexture = m.indexImage >= 0 && m.indexImage < (int)textures.size() ? textures[m.indexImage] : gpu::TextureHandle{};
        auto textureOf = [&](int image) {
            return image >= 0 && image < (int)textures.size() ? textures[image] : gpu::TextureHandle{};
        };
        MaterialTextures more;
        more.emissive = textureOf(m.emissiveImage);
        more.normal = textureOf(m.normalImage);
        more.metallicRoughness = textureOf(m.metallicRoughnessImage);
        more.occlusion = textureOf(m.occlusionImage);
        more.detail = textureOf(m.detailImage);
        materials.push_back(createMaterial(m, texture, indexTexture, more));
        materials.back()->modelTextures = modelTextures;
    }
    std::vector<std::shared_ptr<GpuMesh>> meshes;
    for (const assets::Mesh &m : model.meshes) {
        meshes.push_back(uploadMesh(m));
    }

    std::vector<scene::NodePtr> nodes(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); i++) {
        const assets::Node &n = model.nodes[i];
        scene::NodePtr node;
        if (n.kind == assets::NodeKind::SWITCH) {
            auto sw = scene::make<scene::Switch>();
            sw->setValue(n.switchValue == -1 ? scene::Switch::kAll : n.switchValue < -1 ? scene::Switch::kNone : n.switchValue);
            sw->setMasks(n.switchMasks, n.switchWords);
            if (!n.seqTimes.empty()) {
                sw->setSequence(n.seqTimes, n.seqSwing, n.seqLoops);
            }
            node = sw;
        } else if (n.kind == assets::NodeKind::LOD) {
            auto lod = scene::make<scene::LOD>();
            lod->setRanges(n.lodRanges);
            if (n.hasLodCenter) {
                lod->setCenter(n.lodCenter);
            }
            node = lod;
        } else if (n.kind == assets::NodeKind::BILLBOARD || !n.meshes.empty()) {
            std::shared_ptr<scene::Geode> g;
            if (n.kind == assets::NodeKind::BILLBOARD) {
                auto b = scene::make<scene::Billboard>();
                b->setMode(n.billboardPoint ? scene::Billboard::Mode::Point : scene::Billboard::Mode::Axis);
                g = b;
            } else {
                g = scene::make<scene::Geode>();
            }
            for (int mi : n.meshes) {
                const assets::Mesh &mesh = model.meshes[mi];
                g->addDrawable({meshes[mi], mesh.material >= 0 && mesh.material < (int)materials.size() ? materials[mesh.material] : defaultMaterial_});
            }
            node = g;
        } else {
            node = scene::make<scene::Group>();
        }
        node->setName(n.name);
        node->setMatrix(n.local);
        node->setMask(n.mask);
        node->setIsectMask(n.isectMask);
        nodes[i] = node;
    }
    for (size_t i = 0; i < model.nodes.size(); i++) {
        for (int c : model.nodes[i].children) {
            if (c > 0 && c < (int)nodes.size()) {
                nodes[i]->addChild(nodes[c]);
            }
        }
    }
    if (out) {
        *out = nodes;
    }
    if (nodes.empty()) {
        return scene::make<scene::Group>();
    }
    nodes[0]->setStateFilter(model.defaultState);
    return nodes[0];
}

void Renderer::addBulk(const scene::Drawable &d, uint32_t first, uint32_t count, Vec3 depthAt, Vec3 eye) {
    if (!d.mesh || !d.mesh->indexCount) {
        return;
    }
    MaterialInstance *mat = d.material ? d.material.get() : defaultMaterial_.get();
    DrawItem item;
    item.mesh = d.mesh.get();
    item.material = mat;
    item.world = Mat4(1.0f);
    item.depth = length(depthAt - eye);
    item.order = mat->params.drawOrder;
    item.pipeline = pipelineFor(*mat, d.mesh->primitive);
    item.key = (uint64_t)item.pipeline.id << 48 | (uint64_t)(mat->id & 0xffffff) << 24 | (uint64_t)((uintptr_t)item.mesh >> 4 & 0xffffff);
    item.first = first;
    item.count = count;
    item.bulk = true;
    bool behind = (mat->params.alpha == assets::AlphaMode::BLEND || mat->params.alpha == assets::AlphaMode::ADDITIVE || mat->params.alpha == assets::AlphaMode::MULTIPLY) && mat->params.drawOrder >= 0;
    (behind ? transparent_ : opaque_).push_back(item);
    stats_.drawables++;
}

void Renderer::addItem(const scene::Drawable &d, const Mat4 &world, Vec3 eye) {
    if (!d.mesh || !d.mesh->indexCount) {
        return;
    }
    MaterialInstance *mat = d.material ? d.material.get() : defaultMaterial_.get();
    DrawItem item;
    item.mesh = d.mesh.get();
    item.material = mat;
    item.world = world;
    Vec3 c = transformPoint(world, d.mesh->bounds.center);
    item.depth = length(c - eye);
    item.order = mat->params.drawOrder;
    item.pipeline = pipelineFor(*mat, d.mesh->primitive);
    item.key = (uint64_t)item.pipeline.id << 48 | (uint64_t)(mat->id & 0xffffff) << 24 | (uint64_t)((uintptr_t)item.mesh >> 4 & 0xffffff);
    bool behind = (mat->params.alpha == assets::AlphaMode::BLEND || mat->params.alpha == assets::AlphaMode::ADDITIVE || mat->params.alpha == assets::AlphaMode::MULTIPLY) && mat->params.drawOrder >= 0;
    (behind ? transparent_ : opaque_).push_back(item);
    stats_.drawables++;
}

namespace {

// the placements of a static instancer on the GPU
struct StaticPlacements {
    gpu::BufferHandle buffer;
    uint64_t version = 0;
};

} // namespace

void Renderer::cullStatic(scene::Instancer &node, const Mat4 &world, Vec3 eye) {
    const auto &levels = node.levels();
    const std::vector<scene::Placement> &placements = node.placements();
    auto *data = static_cast<StaticPlacements *>(node.renderData.get());
    if (!data || data->version != node.version()) {
        gpu::Device *dev = &device_;
        auto made = std::shared_ptr<StaticPlacements>(new StaticPlacements, [dev](StaticPlacements *p) {
            dev->destroyBuffer(p->buffer);
            delete p;
        });
        made->buffer = device_.createBuffer(gpu::BufferUsage::VERTEX, placements.data(), placements.size() * sizeof(scene::Placement), false);
        made->version = node.version();
        data = made.get();
        node.renderData = made;
    }
    const uint32_t count = (uint32_t)placements.size();
    stats_.instancesVisited += count;
    // the level and the thinning of the nearest point of the instancer
    Sphere one;
    for (const auto &l : levels) {
        one.extend(l.bounds);
    }
    const Box &box = node.placementBox();
    const Vec3 boxCenter = (box.min + box.max) * 0.5f;
    const float radius = (length(box.max - boxCenter) + (length(one.center) + one.radius) * node.maxPlacementScale()) * maxScale(world);
    const Vec3 center = transformPoint(world, boxCenter);
    const float nearest = std::max(0.0f, length(center - eye) - radius) * options_.lodScale;
    const int level = node.select(nearest);
    if (level < 0) {
        stats_.instancesCulled += count;
        return;
    }
    float keep = 1;
    if (node.thinFrom() > 0 && nearest > node.thinFrom()) {
        keep = node.thinFrom() / nearest;
        keep *= keep;
    }
    const uint32_t drawn = std::max(1u, (uint32_t)std::lround(count * keep));
    stats_.instancesCulled += count - drawn;
    // the kept ones grow so that the forest keeps its cover: their area times the part they stand for
    const Vec4 up(node.up(), 1.0f / std::sqrt((float)drawn / (float)count));
    for (const scene::InstancePart &part : levels[level].parts) {
        const scene::Drawable &d = part.drawable;
        if (!d.mesh || !d.mesh->indexCount) {
            continue;
        }
        MaterialInstance *mat = d.material ? d.material.get() : defaultMaterial_.get();
        DrawItem item;
        item.mesh = d.mesh.get();
        item.material = mat;
        item.world = world;
        item.local = part.local;
        item.up = up;
        item.placements = data->buffer;
        item.placementScale = node.maxPlacementScale() * up.w;
        item.count = drawn;
        item.depth = length(center - eye);
        item.order = mat->params.drawOrder;
        item.pipeline = pipelineFor(*mat, d.mesh->primitive, true);
        item.key = (uint64_t)item.pipeline.id << 48 | (uint64_t)(mat->id & 0xffffff) << 24 | (uint64_t)((uintptr_t)item.mesh >> 4 & 0xffffff);
        bool behind = (mat->params.alpha == assets::AlphaMode::BLEND || mat->params.alpha == assets::AlphaMode::ADDITIVE || mat->params.alpha == assets::AlphaMode::MULTIPLY) && mat->params.drawOrder >= 0;
        (behind ? transparent_ : opaque_).push_back(item);
        stats_.drawables++;
    }
}

void Renderer::cullInstancer(scene::Instancer &node, const Mat4 &world, const Frustum &frustum, bool inside, Vec3 eye) {
    const auto &levels = node.levels();
    if (levels.empty()) {
        return;
    }
    if (node.isStatic() && placementOpaqueShader_ && placementShader_) {
        if (!node.placements().empty()) {
            cullStatic(node, world, eye);
        }
        return;
    }
    Sphere one;
    for (const auto &l : levels) {
        one.extend(l.bounds);
    }
    const float worldScale = maxScale(world);
    instanceScratch_.clear();
    Vec3 kept(0.0f);
    auto keep = [&](int level, const Mat4 &w) {
        instanceScratch_.push_back({level, w});
        kept += Vec3(w[3]);
    };
    for (const Mat4 &m : node.instances()) {
        stats_.instancesVisited++;
        Mat4 w = world * m;
        Sphere s = one.transformed(w);
        if (!inside && frustum.test(s) == Frustum::Outside) {
            stats_.instancesCulled++;
            continue;
        }
        int level = node.select(length(s.center - eye) * options_.lodScale);
        if (level < 0) {
            stats_.instancesCulled++;
            continue;
        }
        keep(level, w);
    }
    // the placements by cell: a cell out of reach or of the view is skipped whole; in the view, its placements are not tested;
    // in one level of detail, the level of its placements is not chosen
    const float reach = levels.back().maxDistance / std::max(options_.lodScale, 1e-6f);
    const float extent = length(one.center) + one.radius;
    const std::vector<scene::Placement> &placements = node.placements();
    for (const scene::Instancer::Cell &cell : node.cells()) {
        const uint32_t n = cell.end - cell.begin;
        stats_.instancesVisited += n;
        const Vec3 boxCenter = (cell.box.min + cell.box.max) * 0.5f;
        const float boxRadius = length(cell.box.max - boxCenter);
        const Sphere s{transformPoint(world, boxCenter), (boxRadius + extent * cell.maxScale) * worldScale};
        const float d = length(s.center - eye);
        if (d - s.radius > reach) {
            stats_.instancesCulled += n;
            continue;
        }
        Frustum::Result test = inside ? Frustum::Inside : frustum.test(s);
        if (test == Frustum::Outside) {
            stats_.instancesCulled += n;
            continue;
        }
        const int nearLevel = node.select(std::max(0.0f, d - s.radius) * options_.lodScale);
        const int farLevel = node.select((d + s.radius) * options_.lodScale);
        if (nearLevel < 0) {
            stats_.instancesCulled += n;
            continue;
        }
        for (uint32_t i = cell.begin; i < cell.end; i++) {
            const scene::Placement &p = placements[i];
            // before its matrix: its sphere from its position and its scale
            const Vec3 at = transformPoint(world, p.position);
            if (test != Frustum::Inside && frustum.test({at, extent * std::max(p.scale, p.scaleUp) * worldScale}) == Frustum::Outside) {
                stats_.instancesCulled++;
                continue;
            }
            const int level = nearLevel == farLevel ? nearLevel : node.select(length(at - eye) * options_.lodScale);
            if (level < 0) {
                stats_.instancesCulled++;
                continue;
            }
            keep(level, world * node.matrixOf(p));
        }
    }
    if (instanceScratch_.empty()) {
        return;
    }
    // one item for each part of each level, with the matrices of its instances; their mean position for the sort
    const Vec3 depthAt = kept / (float)instanceScratch_.size();
    for (int level = 0; level < (int)levels.size(); level++) {
        for (const scene::InstancePart &part : levels[level].parts) {
            const uint32_t first = (uint32_t)bulk_.size();
            for (const auto &[l, w] : instanceScratch_) {
                if (l == level) {
                    bulk_.push_back(w * part.local);
                }
            }
            if (bulk_.size() > first) {
                addBulk(part.drawable, first, (uint32_t)bulk_.size() - first, depthAt, eye);
            }
        }
    }
}

void Renderer::cull(scene::Node &node, const Mat4 &parent, bool parentIdentity, const Frustum &frustum, bool inside, uint32_t state, Vec3 eye) {
    if (!(node.mask() & state)) {
        return;
    }
    state &= node.stateFilter();
    stats_.nodesVisited++;
    if (!inside) {
        Frustum::Result r = frustum.test(parentIdentity ? node.bounds() : node.bounds().transformed(parent));
        if (r == Frustum::Outside) {
            stats_.nodesCulled++;
            return;
        }
        inside = r == Frustum::Inside;
    }
    bool worldIdentity = parentIdentity && node.identity();
    Mat4 world;
    if (node.identity()) {
        world = parent;
    } else if (parentIdentity) {
        world = node.matrix();
    } else {
        world = parent * node.matrix();
    }
    if (node.type() == scene::NodeType::BILLBOARD) {
        auto &bb = static_cast<scene::Billboard &>(node);
        world = world * bb.rotationFor(transformPoint(inverse(world), eye));
        worldIdentity = false;
    }
    if (node.type() == scene::NodeType::GEODE || node.type() == scene::NodeType::BILLBOARD) {
        for (const scene::Drawable &d : static_cast<scene::Geode &>(node).drawables()) {
            addItem(d, world, eye);
        }
    } else if (node.type() == scene::NodeType::INSTANCER) {
        cullInstancer(static_cast<scene::Instancer &>(node), world, frustum, inside, eye);
    }
    const auto &children = node.children();
    switch (node.type()) {
    case scene::NodeType::SWITCH: {
        auto &sw = static_cast<scene::Switch &>(node);
        if (sw.animated()) {
            sw.animate(env_.time);
        }
        for (size_t i = 0; i < children.size(); i++) {
            if (sw.isActive((int)i)) {
                cull(*children[i], world, worldIdentity, frustum, inside, state, eye);
            }
        }
        break;
    }
    case scene::NodeType::LOD: {
        auto &lod = static_cast<scene::LOD &>(node);
        Vec3 c = worldIdentity ? lod.center() : transformPoint(world, lod.center());
        int i = lod.select(length(c - eye) * options_.lodScale);
        if (i >= 0) {
            cull(*children[i], world, worldIdentity, frustum, inside, state, eye);
        }
        break;
    }
    default:
        for (const scene::NodePtr &c : children) {
            cull(*c, world, worldIdentity, frustum, inside, state, eye);
        }
    }
}

void Renderer::render(scene::Node &root, const Camera &cam, int x, int y, int width, int height) {
    stats_ = {};
    opaque_.clear();
    bulk_.clear();
    transparent_.clear();
    if (!shader_) {
        return;
    }

    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point a, clock::time_point b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    auto t0 = clock::now();
    Mat4 viewProj = cam.projection * cam.view;
    if (!options_.freezeCulling || !frozen_) {
        cullViewProj_ = viewProj;
        cullEye_ = cam.position;
    }
    frozen_ = options_.freezeCulling;
    cull(root, Mat4(1.0f), true, Frustum::fromMatrix(cullViewProj_), !options_.frustumCulling, cam.mask, cullEye_);
    auto t1 = clock::now();
    if (options_.sortByState) {
        std::sort(opaque_.begin(), opaque_.end(), [](const DrawItem &a, const DrawItem &b) {
            const int la = decalLayer(*a.material);
            const int lb = decalLayer(*b.material);
            return a.order != b.order ? a.order < b.order : la != lb ? la < lb : a.key < b.key;
        });
    } else {
        std::stable_sort(opaque_.begin(), opaque_.end(), [](const DrawItem &a, const DrawItem &b) {
            return a.order != b.order ? a.order < b.order : decalLayer(*a.material) < decalLayer(*b.material);
        });
    }
    for (DrawItem &it : transparent_) {
        // an item of instances keeps the depth of their mean position
        if (!it.bulk && !it.placements) {
            it.depth = length(transformPoint(it.world, it.mesh->bounds.center) - cam.position);
        }
    }
    std::sort(transparent_.begin(), transparent_.end(), [](const DrawItem &a, const DrawItem &b) {
        return a.order != b.order ? a.order < b.order : a.depth > b.depth;
    });
    auto t2 = clock::now();
    stats_.opaqueItems = (uint32_t)opaque_.size();
    stats_.transparentItems = (uint32_t)transparent_.size();

    casters_.clear();
    const int cascades = std::clamp(options_.shadowCascades, 1, kMaxShadowCascades);
    const int columns = cascades > 1 ? 2 : 1;
    const int rows = cascades > 2 ? 2 : 1;
    const int size = std::clamp(options_.shadowMapSize, 64, std::max(64, (int)device_.limits().maxTextureSize / columns));
    bool shadows = options_.shadows && options_.lighting && shadowPipeline_ && shadowViews(cam, size);
    if (shadows) {
        size_t o = opaque_.size();
        size_t t = transparent_.size();
        const RenderStats keep = stats_;
        // a mesh whose box covers all the area of the shadows across (X and Y) and rises above it (a sky box, a dome, a lid over
        // the scene) is around everything: its shadow would cover it all. Its sides can go down to the ground or under it (the sky
        // of Macau). A terrain of one mesh stays under the top of the area: it keeps its shadows. The area of the farthest cascade for
        // all: a hill can cover the area of a near one.
        const Sphere area = cascades_.back().area;
        auto surrounds = [&area](const DrawItem &it) {
            const Box &b = it.mesh->box;
            if (b.empty()) {
                return false;
            }
            Box w;
            for (int k = 0; k < 8; k++) {
                w.extend(transformPoint(it.world, {k & 1 ? b.max.x : b.min.x, k & 2 ? b.max.y : b.min.y, k & 4 ? b.max.z : b.min.z}));
            }
            const Vec3 lo = area.center - Vec3(area.radius);
            const Vec3 hi = area.center + Vec3(area.radius);
            return w.min.x <= lo.x && w.min.y <= lo.y && w.max.x >= hi.x && w.max.y >= hi.y && w.max.z >= hi.z;
        };
        // a mesh that faces inward and is as large as the scene (half its radius or more): a sky dome, even seen from outside.
        // The rooms face inward too, but they are small in the scene: they keep their shadows.
        const float sceneRadius = root.bounds().radius;
        auto sky = [sceneRadius](const DrawItem &it) {
            if (!it.mesh->inward) {
                return false;
            }
            const float scale = std::max({length(Vec3(it.world[0])), length(Vec3(it.world[1])), length(Vec3(it.world[2]))});
            return it.mesh->bounds.radius * scale >= 0.5f * sceneRadius;
        };
        auto casts = [this, &surrounds, &sky](const DrawItem &it) {
            const assets::Material &m = it.material->params;
            bool solid = m.alpha == assets::AlphaMode::NONE || m.alpha == assets::AlphaMode::MASK || (m.alpha == assets::AlphaMode::BLEND && m.blendDepthWrite);
            if (!m.castShadows || !solid || !m.depthWrite || m.depthEqual || it.mesh->primitive != assets::Primitive::TRIANGLES) {
                return false;
            }
            if (it.placements) {
                return bool(cutsOut(*it.material) ? placementCutoutShadowPipeline_ : placementShadowPipeline_);
            }
            return !sky(it) && !surrounds(it);
        };
        for (Cascade &cascade : cascades_) {
            cull(root, Mat4(1.0f), true, Frustum::fromMatrix(cascade.viewProj), false, cam.mask & options_.shadowMask, cullEye_);
            // smaller than a texel, its shadow would not show
            auto tiny = [&cascade](const DrawItem &it) {
                if (it.bulk) {
                    return false;
                }
                const float scale = std::max({length(Vec3(it.world[0])), length(Vec3(it.world[1])), length(Vec3(it.world[2]))});
                return it.mesh->bounds.radius * scale * it.placementScale * 2 < cascade.texel;
            };
            cascade.firstCaster = casters_.size();
            for (size_t i = o; i < opaque_.size(); i++) {
                if (casts(opaque_[i]) && !tiny(opaque_[i])) {
                    casters_.push_back(opaque_[i]);
                }
            }
            for (size_t i = t; i < transparent_.size(); i++) {
                if (casts(transparent_[i]) && !tiny(transparent_[i])) {
                    casters_.push_back(transparent_[i]);
                }
            }
            opaque_.resize(o);
            transparent_.resize(t);
            cascade.casterCount = casters_.size() - cascade.firstCaster;
            std::sort(casters_.begin() + (std::ptrdiff_t)cascade.firstCaster, casters_.end(), [](const DrawItem &a, const DrawItem &b) {
                return a.mesh != b.mesh ? a.mesh < b.mesh : !a.placements && b.placements;
            });
        }
        stats_ = keep;
        stats_.shadowCasters = (uint32_t)casters_.size();
        if (!shadowMap_ || shadowMapSize_ != size || shadowColumns_ != columns || shadowRows_ != rows) {
            device_.destroyRenderTarget(shadowMap_);
            gpu::RenderTargetDesc rd;
            rd.width = size * columns;
            rd.height = size * rows;
            rd.shadow = true;
            shadowMap_ = device_.createRenderTarget(rd);
            shadowMapSize_ = size;
            shadowColumns_ = columns;
            shadowRows_ = rows;
        }
        shadows = (bool)shadowMap_;
    }
    auto t2s = clock::now();

    FrameBlock fb{};
    copyMat(fb.view, cam.view);
    copyMat(fb.projection, cam.projection);
    copyMat(fb.viewProjection, viewProj);
    Vec3 l = normalize(transformVector(cam.view, -env_.lightDirection));
    copyVec(fb.lightDirection, l, 0);
    copyVec(fb.lightColor, env_.lightColor, 1);
    copyVec(fb.ambient, env_.ambient, 1);
    copyVec(fb.fogColor, env_.fogColor, 1);
    fb.fogParams[0] = env_.fogStart;
    fb.fogParams[1] = env_.fogEnd;
    fb.fogParams[2] = env_.fog ? 1.0f : 0.0f;
    fb.time[0] = env_.time;
    fb.time[1] = env_.emission;
    copyVec(fb.envSky, env_.envSky, 1);
    copyVec(fb.envHorizon, env_.envHorizon, 1);
    copyVec(fb.envGround, env_.envGround, 1);
    copyVec(fb.worldUp, normalize(transformVector(cam.view, axes::kUp)), 0);
    fb.options[0] = options_.textures && !wireframe_ ? 1.0f : 0.0f;
    fb.options[1] = options_.lighting ? 1.0f : 0.0f;
    fb.options[2] = options_.flatShading ? 1.0f : 0.0f;
    fb.options[3] = options_.rampGouraud ? 1.0f : 0.0f;
    if (shadows) {
        for (size_t i = 0; i < cascades_.size(); i++) {
            const Cascade &c = cascades_[i];
            copyMat(fb.cascades[i], c.viewProj);
            fb.cascadeParams[i][0] = options_.shadowNormalOffset * c.texel;
            fb.cascadeParams[i][1] = options_.shadowBias * c.texel / c.depth;
            fb.cascadeParams[i][2] = c.depth / c.area.radius;
        }
        fb.shadowParams[0] = (float)cascades_.size();
        fb.shadowParams[1] = 1.0f / (float)(shadowMapSize_ * shadowColumns_);
        fb.shadowParams[2] = 1.0f / (float)(shadowMapSize_ * shadowRows_);
        fb.shadowParams2[0] = (float)shadowColumns_;
        fb.shadowParams2[1] = (float)shadowRows_;
    }
    fb.shadowParams[3] = options_.shadowStrength;
    device_.updateBuffer(frameUniforms_, 0, &fb, sizeof fb);

    size_t count = 0;
    for (auto *list : {&opaque_, &transparent_, &casters_}) {
        for (const DrawItem &it : *list) {
            count += it.placements ? 0 : it.count;
        }
    }
    instanceData_.resize(std::max<size_t>(count, 1) * 16);
    // the Draw block of each item of placements
    const size_t drawStride = (sizeof(DrawBlock) + device_.limits().uniformBufferAlignment - 1) / device_.limits().uniformBufferAlignment * device_.limits().uniformBufferAlignment;
    drawData_.clear();
    for (auto *list : {&opaque_, &transparent_, &casters_}) {
        for (DrawItem &it : *list) {
            if (!it.placements) {
                continue;
            }
            it.drawOffset = (uint32_t)drawData_.size();
            drawData_.resize(drawData_.size() + drawStride);
            DrawBlock *b = reinterpret_cast<DrawBlock *>(&drawData_[it.drawOffset]);
            copyMat(b->world, it.world);
            copyMat(b->local, it.local);
            copyVec(b->up, Vec3(it.up), it.up.w);
        }
    }
    if (!drawData_.empty()) {
        if (drawData_.size() > drawCapacity_) {
            device_.destroyBuffer(drawUniforms_);
            drawCapacity_ = std::max(drawData_.size(), drawCapacity_ * 2);
            drawUniforms_ = device_.createBuffer(gpu::BufferUsage::UNIFORM, nullptr, drawCapacity_, true);
        }
        device_.updateBuffer(drawUniforms_, 0, drawData_.data(), drawData_.size());
    }
    size_t k = 0;
    for (auto *list : {&opaque_, &transparent_, &casters_}) {
        for (DrawItem &it : *list) {
            if (it.placements) {
                continue;
            }
            it.offset = (uint32_t)k;
            if (it.bulk) {
                std::memcpy(&instanceData_[16 * k], dataOf(bulk_[it.first]), 64 * (size_t)it.count);
            } else {
                std::memcpy(&instanceData_[16 * k], dataOf(it.world), 64);
            }
            k += it.count;
        }
    }
    size_t bytes = instanceData_.size() * sizeof(float);
    if (bytes > instanceCapacity_) {
        device_.destroyBuffer(instanceBuffer_);
        instanceCapacity_ = std::max(bytes, instanceCapacity_ * 2);
        instanceBuffer_ = device_.createBuffer(gpu::BufferUsage::VERTEX, nullptr, instanceCapacity_, true);
    }
    device_.updateBuffer(instanceBuffer_, 0, instanceData_.data(), bytes);
    auto t3 = clock::now();

    if (shadows) {
        drawShadows();
    }
    gpu::ClearValues clear;
    clear.r = env_.clearColor.x;
    clear.g = env_.clearColor.y;
    clear.b = env_.clearColor.z;
    clear.a = env_.clearColor.w;
    clear.color = options_.clear;
    clear.depth = options_.clear;
    device_.beginPass(target_, x, y, width, height, clear);
    device_.bindUniformBuffer(FRAME_SLOT, frameUniforms_, 0, sizeof(FrameBlock));
    if (shadowMap_) {
        device_.bindTexture(1, device_.renderTargetTexture(shadowMap_));
    }
    const GpuMesh *lastMesh = nullptr;
    const MaterialInstance *lastMaterial = nullptr;
    drawItems(opaque_, false, lastMesh, lastMaterial);
    // the decals write their depth after all the opaque items, as the layers of Performer: the transparent items under them are hidden
    drawItems(opaque_, true, lastMesh, lastMaterial);
    drawItems(transparent_, false, lastMesh, lastMaterial);
    device_.endPass();
    stats_.gpu = device_.takeStats();
    auto t4 = clock::now();
    stats_.cullMs = ms(t0, t1);
    stats_.sortMs = ms(t1, t2);
    stats_.shadowMs = ms(t2, t2s);
    stats_.uploadMs = ms(t2, t3);
    stats_.drawMs = ms(t3, t4);
}

void Renderer::drawItems(const std::vector<DrawItem> &items, bool decalDepth, const GpuMesh *&lastMesh, const MaterialInstance *&lastMaterial) {
    for (size_t i = 0; i < items.size();) {
        const DrawItem &it = items[i];
        const assets::AlphaMode alpha = it.material->params.alpha;
        if (decalDepth && (decalLayer(*it.material) == 0 || (alpha != assets::AlphaMode::NONE && alpha != assets::AlphaMode::MASK))) {
            i++;
            continue;
        }
        size_t j = i + 1;
        uint32_t instances = it.count;
        while (!it.placements && options_.instancing && j < items.size() && !items[j].placements && items[j].mesh == it.mesh && items[j].material == it.material && items[j].pipeline == it.pipeline) {
            instances += items[j].count;
            j++;
        }
        device_.bindPipeline(decalDepth ? pipelineFor(*it.material, it.mesh->primitive, bool(it.placements), true) : it.pipeline);
        if (it.material != lastMaterial) {
            device_.bindUniformBuffer(MATERIAL_SLOT, it.material->uniforms, 0, sizeof(MaterialBlock));
            device_.bindTexture(0, it.material->texture ? it.material->texture : white_);
            if (it.material->indexTexture) {
                device_.bindTexture(2, it.material->indexTexture);
            }
            device_.bindTexture(3, it.material->emissiveTexture ? it.material->emissiveTexture : white_);
            device_.bindTexture(4, it.material->normalTexture ? it.material->normalTexture : white_);
            device_.bindTexture(5, it.material->metallicRoughnessTexture ? it.material->metallicRoughnessTexture : white_);
            device_.bindTexture(6, it.material->occlusionTexture ? it.material->occlusionTexture : white_);
            device_.bindTexture(7, it.material->detailTexture ? it.material->detailTexture : white_);
            lastMaterial = it.material;
        }
        if (it.mesh != lastMesh) {
            device_.bindVertexBuffer(0, it.mesh->vertices);
            device_.bindIndexBuffer(it.mesh->indices, gpu::IndexType::U32);
            lastMesh = it.mesh;
        }
        if (it.placements) {
            device_.bindUniformBuffer(DRAW_SLOT, drawUniforms_, it.drawOffset, sizeof(DrawBlock));
            device_.bindVertexBuffer(1, it.placements, 0);
        } else {
            device_.bindVertexBuffer(1, instanceBuffer_, (size_t)it.offset * kInstanceStride);
        }
        device_.drawIndexed(it.mesh->indexCount, 0, 0, instances);
        i = j;
    }
}

// for each cascade, the smallest sphere about its part of the view, its center snapped to the texels so that the shadows do not shimmer
bool Renderer::shadowViews(const Camera &cam, int size) {
    cascades_.clear();
    if (length(env_.lightDirection) < 1e-6f) {
        return false;
    }
    const Vec3 dir = normalize(env_.lightDirection);
    const float end = std::min(options_.shadowDistance, cam.zfar);
    if (end <= cam.znear) {
        return false;
    }
    // the 4 edges of the view in its own space, as lines: the areas stay the same while the view turns
    const Mat4 inv = inverse(cam.projection);
    Vec3 edge[4];
    Vec3 slope[4];
    int k = 0;
    for (float x : {-1.0f, 1.0f}) {
        for (float y : {-1.0f, 1.0f}) {
            const Vec4 a = inv * Vec4(x, y, -1, 1);
            const Vec4 b = inv * Vec4(x, y, 0, 1);
            const Vec3 p = Vec3(a) / a.w;
            const Vec3 q = Vec3(b) / b.w;
            slope[k] = (q - p) / (p.z - q.z);
            edge[k] = p + slope[k] * p.z;
            k++;
        }
    }
    const Mat4 world = inverse(cam.view);
    const Vec3 up = std::abs(dot(dir, axes::kUp)) > 0.99f ? axes::kForward : axes::kUp;
    const Mat4 view = glm::lookAt(Vec3(0.0f), dir, up);
    const int count = std::clamp(options_.shadowCascades, 1, kMaxShadowCascades);
    const float ratio = std::max(1.1f, options_.shadowCascadeRatio);
    float from = cam.znear;
    for (int i = 0; i < count; i++) {
        const float to = end / std::pow(ratio, (float)(count - 1 - i));
        if (to <= from) {
            continue;
        }
        Vec3 corners[8];
        Vec3 nearCenter(0.0f);
        Vec3 farCenter(0.0f);
        for (int j = 0; j < 4; j++) {
            corners[j] = edge[j] + slope[j] * from;
            corners[j + 4] = edge[j] + slope[j] * to;
            nearCenter += corners[j] * 0.25f;
            farCenter += corners[j + 4] * 0.25f;
        }
        from = to;
        // its center on the axis of the part, where the farthest corner is the nearest
        auto radiusAt = [&](float t) {
            const Vec3 c = nearCenter + (farCenter - nearCenter) * t;
            float r = 0;
            for (const Vec3 &p : corners) {
                r = std::max(r, length(p - c));
            }
            return r;
        };
        float lo = 0;
        float hi = 1;
        for (int step = 0; step < 32; step++) {
            const float a = lo + (hi - lo) / 3;
            const float b = hi - (hi - lo) / 3;
            if (radiusAt(a) < radiusAt(b)) {
                hi = b;
            } else {
                lo = a;
            }
        }
        float r = radiusAt((lo + hi) * 0.5f);
        if (r <= 0) {
            continue;
        }
        // rounded up to a 16th of its power of two: the rounding errors of the projection do not change the texels
        const float q = std::exp2(std::floor(std::log2(r)) - 4);
        r = std::ceil(r / q) * q;
        Cascade c;
        c.texel = 2 * r / (float)size;
        c.area = {transformPoint(world, nearCenter + (farCenter - nearCenter) * ((lo + hi) * 0.5f)), r};
        Vec3 lc = transformPoint(view, c.area.center);
        lc.x = std::floor(lc.x / c.texel) * c.texel;
        lc.y = std::floor(lc.y / c.texel) * c.texel;
        const float reach = std::max(0.0f, options_.shadowCasterReach);
        c.depth = 2 * r + reach;
        c.viewProj = glm::ortho(lc.x - r, lc.x + r, lc.y - r, lc.y + r, -lc.z - r - reach, -lc.z + r) * view;
        cascades_.push_back(c);
    }
    return !cascades_.empty();
}

// the casters of each cascade into its tile
void Renderer::drawShadows() {
    const size_t alignment = device_.limits().uniformBufferAlignment;
    const size_t stride = (sizeof(Mat4) + alignment - 1) / alignment * alignment;
    std::vector<uint8_t> matrices(stride * kMaxShadowCascades);
    for (size_t i = 0; i < cascades_.size(); i++) {
        std::memcpy(&matrices[i * stride], dataOf(cascades_[i].viewProj), sizeof(Mat4));
    }
    if (!shadowUniforms_) {
        shadowUniforms_ = device_.createBuffer(gpu::BufferUsage::UNIFORM, nullptr, matrices.size(), true);
    }
    device_.updateBuffer(shadowUniforms_, 0, matrices.data(), matrices.size());
    gpu::ClearValues clear;
    clear.color = false;
    device_.beginPass(shadowMap_, 0, 0, shadowMapSize_ * shadowColumns_, shadowMapSize_ * shadowRows_, clear);
    device_.endPass();
    clear.depth = false;
    for (size_t c = 0; c < cascades_.size(); c++) {
        const int column = (int)c % shadowColumns_;
        const int row = (int)c / shadowColumns_;
        device_.beginPass(shadowMap_, column * shadowMapSize_, row * shadowMapSize_, shadowMapSize_, shadowMapSize_, clear);
        device_.bindUniformBuffer(CASCADE_SLOT, shadowUniforms_, c * stride, sizeof(Mat4));
        const GpuMesh *lastMesh = nullptr;
        const size_t end = cascades_[c].firstCaster + cascades_[c].casterCount;
        for (size_t i = cascades_[c].firstCaster; i < end;) {
            const DrawItem &it = casters_[i];
            size_t j = i + 1;
            uint32_t instances = it.count;
            while (!it.placements && options_.instancing && j < end && casters_[j].mesh == it.mesh && !casters_[j].placements) {
                instances += casters_[j].count;
                j++;
            }
            const bool cutout = it.placements && cutsOut(*it.material);
            device_.bindPipeline(!it.placements ? shadowPipeline_ : cutout ? placementCutoutShadowPipeline_ : placementShadowPipeline_);
            if (cutout) {
                device_.bindUniformBuffer(MATERIAL_SLOT, it.material->uniforms, 0, sizeof(MaterialBlock));
                device_.bindTexture(0, it.material->texture ? it.material->texture : white_);
            }
            if (it.mesh != lastMesh) {
                device_.bindVertexBuffer(0, it.mesh->vertices);
                device_.bindIndexBuffer(it.mesh->indices, gpu::IndexType::U32);
                lastMesh = it.mesh;
            }
            if (it.placements) {
                device_.bindUniformBuffer(DRAW_SLOT, drawUniforms_, it.drawOffset, sizeof(DrawBlock));
                device_.bindVertexBuffer(1, it.placements, 0);
            } else {
                device_.bindVertexBuffer(1, instanceBuffer_, (size_t)it.offset * kInstanceStride);
            }
            device_.drawIndexed(it.mesh->indexCount, 0, 0, instances);
            i = j;
        }
        device_.endPass();
    }
}

} // namespace r4::render
