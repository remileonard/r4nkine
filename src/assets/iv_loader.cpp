// iv_loader.cpp - the Open Inventor files of SGI (.iv), ASCII or binary, versions 1.0 to 2.1, Y-up.
// The file is read as a tree of nodes with their fields (DEF and USE share a node), then traversed with the state of Inventor:
// a node changes the state for the nodes after it, a Separator keeps its changes inside. Each transform starts a node of the
// model, under which the rest of its group goes; the shapes become meshes under the current node.
// Read: Separator, Group, TransformSeparator, Switch, LOD, LevelOfDetail (its first child), Array, MultipleCopy, File; Transform,
// Translation, Rotation, RotationXYZ, Scale, MatrixTransform, Units; Rotor, Pendulum and Shuttle (Model::animators); Material,
// BaseColor, MaterialBinding, NormalBinding, LightModel, ShapeHints, Complexity, DrawStyle INVISIBLE; Coordinate3, Coordinate4,
// Normal, TextureCoordinate2, Texture2 (a file or an image in the file); Cube, Sphere, Cylinder, Cone, IndexedFaceSet, FaceSet,
// TriangleStripSet, IndexedTriangleStripSet, QuadMesh, IndexedLineSet, LineSet, PointSet. The other nodes (lights, cameras, text)
// are skipped, their children traversed.
#include "polygon.h"
#include "r4/assets/model.h"
#include "r4/axes.h"

#include <cmath>
#include <set>
#include <cstring>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>

namespace r4::assets {

namespace {

constexpr float kPi = 3.14159265358979f;

struct IvNode;
using IvNodeP = std::shared_ptr<IvNode>;

struct IvNode {
    std::string type;
    std::string name; // DEF
    std::map<std::string, std::vector<std::string>> fields;
    std::map<std::string, IvNodeP> nodeFields; // the fields whose value is a node (vertexProperty)
    std::vector<IvNodeP> children;

    const IvNode *nodeField(const std::string &f) const {
        auto it = nodeFields.find(f);
        return it == nodeFields.end() ? nullptr : it->second.get();
    }

    const std::vector<std::string> *field(const std::string &f) const {
        auto it = fields.find(f);
        return it == fields.end() ? nullptr : &it->second;
    }
    std::vector<float> floats(const std::string &f) const {
        std::vector<float> v;
        if (const auto *w = field(f)) {
            for (const std::string &s : *w) {
                v.push_back(std::strtof(s.c_str(), nullptr));
            }
        }
        return v;
    }
    std::vector<int> ints(const std::string &f) const {
        std::vector<int> v;
        if (const auto *w = field(f)) {
            for (const std::string &s : *w) {
                // 64 bits on every system (a long has 32 on Windows): 0xffffffff and -1 give the same int
                v.push_back((int)(uint32_t)std::strtoll(s.c_str(), nullptr, 0));
            }
        }
        return v;
    }
    float number(const std::string &f, float def) const {
        const auto v = floats(f);
        return v.empty() ? def : v[0];
    }
    Vec3 vec3(const std::string &f, Vec3 def) const {
        const auto v = floats(f);
        return v.size() >= 3 ? Vec3(v[0], v[1], v[2]) : def;
    }
    std::string word(const std::string &f, const std::string &def = "") const {
        const auto *w = field(f);
        return w && !w->empty() ? (*w)[0] : def;
    }
    // a word of a bit mask: "(SIDES | TOP)", "ALL"
    bool hasWord(const std::string &f, const std::string &w) const {
        if (const auto *v = field(f)) {
            for (const std::string &s : *v) {
                if (s == w) {
                    return true;
                }
            }
        }
        return false;
    }
};

bool isNumber(const std::string &t) {
    if (t.empty()) {
        return false;
    }
    const char c = t[0];
    return (c >= '0' && c <= '9') || ((c == '-' || c == '+' || c == '.') && t.size() > 1);
}

struct Parser {
    std::vector<std::string> tokens;
    size_t pos = 0;
    std::map<std::string, IvNodeP> defs;
    std::string error;

    void tokenize(const std::string &text) {
        size_t i = 0;
        while (i < text.size()) {
            const char c = text[i];
            if (c == '#') {
                while (i < text.size() && text[i] != '\n') {
                    i++;
                }
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',') {
                i++;
            } else if (c == '{' || c == '}' || c == '[' || c == ']' || c == '(' || c == ')' || c == '|') {
                tokens.push_back(std::string(1, c));
                i++;
            } else if (c == '"') {
                std::string s;
                i++;
                while (i < text.size() && text[i] != '"') {
                    if (text[i] == '\\' && i + 1 < text.size()) {
                        i++;
                    }
                    s += text[i++];
                }
                i++;
                tokens.push_back("\"" + s);
            } else {
                std::string w;
                while (i < text.size() && std::string(" \t\r\n,{}[]()|#\"").find(text[i]) == std::string::npos) {
                    w += text[i++];
                }
                tokens.push_back(w);
            }
        }
    }
    const std::string &peek(size_t ahead = 0) const {
        static const std::string none;
        return pos + ahead < tokens.size() ? tokens[pos + ahead] : none;
    }
    std::string next() {
        return pos < tokens.size() ? tokens[pos++] : std::string();
    }
    // a string token without its quote
    static std::string text(const std::string &t) {
        return !t.empty() && t[0] == '"' ? t.substr(1) : t;
    }

    IvNodeP node(int depth = 0) {
        if (depth > 200 || pos >= tokens.size()) {
            error = "nodes nested too deep or the file cut";
            return nullptr;
        }
        std::string t = next();
        if (t == "USE") {
            const std::string name = next();
            auto it = defs.find(name);
            return it == defs.end() ? nullptr : it->second;
        }
        std::string name;
        if (t == "DEF") {
            name = next();
            t = next();
        }
        if (peek() != "{") {
            error = "{ expected after " + t;
            return nullptr;
        }
        next();
        auto n = std::make_shared<IvNode>();
        n->type = t;
        n->name = name;
        if (!name.empty()) {
            defs[name] = n; // a USE inside it names it already
        }
        while (pos < tokens.size() && peek() != "}") {
            const std::string &a = peek();
            if (a == "DEF" || a == "USE" || peek(1) == "{") {
                if (IvNodeP c = node(depth + 1)) {
                    n->children.push_back(c);
                } else if (!error.empty()) {
                    return nullptr;
                }
                continue;
            }
            const std::string f = next();
            if (peek() == "DEF" || peek() == "USE" || peek(1) == "{") {
                n->nodeFields[f] = node(depth + 1);
                if (!error.empty()) {
                    return nullptr;
                }
                continue;
            }
            std::vector<std::string> &v = n->fields[f];
            v.clear();
            if (peek() == "[" || peek() == "(") {
                const std::string close = peek() == "[" ? "]" : ")";
                next();
                while (pos < tokens.size() && peek() != close) {
                    const std::string w = next();
                    if (w != "|") {
                        v.push_back(text(w));
                    }
                }
                next();
            } else if (isNumber(peek())) {
                while (isNumber(peek())) {
                    v.push_back(next());
                }
            } else if (peek() != "}") {
                v.push_back(text(next()));
                while (peek() == "|") {
                    next();
                    v.push_back(text(next()));
                }
            }
        }
        next(); // }
        return n;
    }
};

// The binary files: big-endian words; a string is its length, then its characters to a multiple of 4. A node is its type
// (or DEF name type, USE name, NULL), in 2.1 its flags (2: a group), the count of its fields, each field its name, its
// value and in 2.1 its flags, then for a group the count of its children and the children. The values carry no type: it
// comes from the field. The values are turned into the words of the ASCII files, so that the rest reads both.
std::string fieldType(const std::string &node, const std::string &field) {
    // Mx: a list (its count first); f float, v2 v3 v4, r rotation (axis, angle), m matrix, i a word, s string (the enums
    // too), img image, node
    static const std::map<std::string, std::string> byNode = {{"Coordinate4.point", "Mv4"}, {"TextureCoordinate2.point", "Mv2"}, {"Complexity.value", "f"}, {"Text2.string", "Ms"}, {"Text3.string", "Ms"}, {"AsciiText.string", "Ms"}, {"AsciiText.width", "Mf"}, {"Text3.width", "Mf"}, {"MultipleCopy.matrix", "Mm"}, {"Blinker.whichChild", "i"}, {"Label.label", "s"}, {"Texture2Transform.translation", "v2"}, {"Texture2Transform.rotation", "f"}, {"Texture2Transform.scaleFactor", "v2"}, {"Texture2Transform.center", "v2"}, {"ProfileCoordinate2.point", "Mv2"}, {"ProfileCoordinate3.point", "Mv3"}};
    static const std::map<std::string, std::string> byField = {{"translation", "v3"},
                                                               {"rotation", "r"},
                                                               {"scaleFactor", "v3"},
                                                               {"scaleOrientation", "r"},
                                                               {"center", "v3"},
                                                               {"angle", "f"},
                                                               {"axis", "s"},
                                                               {"matrix", "m"},
                                                               {"ambientColor", "Mv3"},
                                                               {"diffuseColor", "Mv3"},
                                                               {"specularColor", "Mv3"},
                                                               {"emissiveColor", "Mv3"},
                                                               {"shininess", "Mf"},
                                                               {"transparency", "Mf"},
                                                               {"rgb", "Mv3"},
                                                               {"value", "s"},
                                                               {"model", "s"},
                                                               {"vertexOrdering", "s"},
                                                               {"shapeType", "s"},
                                                               {"faceType", "s"},
                                                               {"creaseAngle", "f"},
                                                               {"type", "s"},
                                                               {"textureQuality", "f"},
                                                               {"style", "s"},
                                                               {"pointSize", "f"},
                                                               {"lineWidth", "f"},
                                                               {"linePattern", "i"},
                                                               {"point", "Mv3"},
                                                               {"vector", "Mv3"},
                                                               {"filename", "s"},
                                                               {"image", "img"},
                                                               {"wrapS", "s"},
                                                               {"wrapT", "s"},
                                                               {"blendColor", "v3"},
                                                               {"width", "f"},
                                                               {"height", "f"},
                                                               {"depth", "f"},
                                                               {"radius", "f"},
                                                               {"parts", "s"},
                                                               {"bottomRadius", "f"},
                                                               {"coordIndex", "Mi"},
                                                               {"materialIndex", "Mi"},
                                                               {"normalIndex", "Mi"},
                                                               {"textureCoordIndex", "Mi"},
                                                               {"vertexProperty", "node"},
                                                               {"startIndex", "i"},
                                                               {"numVertices", "Mi"},
                                                               {"verticesPerColumn", "i"},
                                                               {"verticesPerRow", "i"},
                                                               {"numPoints", "i"},
                                                               {"vertex", "Mv3"},
                                                               {"normal", "Mv3"},
                                                               {"texCoord", "Mv2"},
                                                               {"orderedRGBA", "Mi"},
                                                               {"materialBinding", "s"},
                                                               {"normalBinding", "s"},
                                                               {"string", "s"},
                                                               {"renderCaching", "s"},
                                                               {"boundingBoxCaching", "s"},
                                                               {"renderCulling", "s"},
                                                               {"pickCulling", "s"},
                                                               {"whichChild", "i"},
                                                               {"range", "Mf"},
                                                               {"screenArea", "Mf"},
                                                               {"viewportMapping", "s"},
                                                               {"position", "v3"},
                                                               {"orientation", "r"},
                                                               {"aspectRatio", "f"},
                                                               {"nearDistance", "f"},
                                                               {"farDistance", "f"},
                                                               {"focalDistance", "f"},
                                                               {"heightAngle", "f"},
                                                               {"on", "i"},
                                                               {"intensity", "f"},
                                                               {"color", "v3"},
                                                               {"direction", "v3"},
                                                               {"location", "v3"},
                                                               {"dropOffRate", "f"},
                                                               {"cutOffAngle", "f"},
                                                               {"ambientIntensity", "f"},
                                                               {"attenuation", "v3"},
                                                               {"fogType", "s"},
                                                               {"fogColor", "v3"},
                                                               {"fogVisibility", "f"},
                                                               {"units", "s"},
                                                               {"name", "s"},
                                                               {"size", "f"},
                                                               {"spacing", "f"},
                                                               {"justification", "s"},
                                                               {"speed", "f"},
                                                               {"rotation0", "r"},
                                                               {"rotation1", "r"},
                                                               {"translation0", "v3"},
                                                               {"translation1", "v3"},
                                                               {"numElements1", "i"},
                                                               {"numElements2", "i"},
                                                               {"numElements3", "i"},
                                                               {"separation1", "v3"},
                                                               {"separation2", "v3"},
                                                               {"separation3", "v3"},
                                                               {"origin", "s"},
                                                               {"policy", "s"},
                                                               {"label", "s"},
                                                               {"directionS", "v3"},
                                                               {"directionT", "v3"},
                                                               {"numUControlPoints", "i"},
                                                               {"numVControlPoints", "i"},
                                                               {"numSControlPoints", "i"},
                                                               {"numTControlPoints", "i"},
                                                               {"uKnotVector", "Mf"},
                                                               {"vKnotVector", "Mf"},
                                                               {"sKnotVector", "Mf"},
                                                               {"tKnotVector", "Mf"},
                                                               {"numControlPoints", "i"},
                                                               {"knotVector", "Mf"},
                                                               {"index", "Mi"},
                                                               {"linkage", "s"}};
    auto it = byNode.find(node + "." + field);
    if (it != byNode.end()) {
        return it->second;
    }
    auto f = byField.find(field);
    return f == byField.end() ? std::string() : f->second;
}

struct BinaryReader {
    const std::string &d;
    size_t pos;
    bool v21; // 2.1: the flags of the nodes and of the fields
    std::map<std::string, IvNodeP> defs;
    std::string error;

    uint32_t u32() {
        if (pos + 4 > d.size()) {
            error = "the file cut";
            pos = d.size();
            return 0;
        }
        const auto *p = (const unsigned char *)d.data() + pos;
        pos += 4;
        return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    std::string f32() {
        const uint32_t u = u32();
        float f;
        std::memcpy(&f, &u, 4);
        char b[32];
        std::snprintf(b, sizeof b, "%.9g", f);
        return b;
    }
    std::string str() {
        const uint32_t n = u32();
        if (n > d.size() - std::min(pos, d.size())) {
            error = "a string out of the file";
            pos = d.size();
            return {};
        }
        std::string out = d.substr(pos, n);
        pos += (n + 3) & ~3u;
        return out;
    }
    void one(const std::string &t, std::vector<std::string> &v) {
        const int floats = t == "f" ? 1 : t == "v2" ? 2 : t == "v3" ? 3 : t == "v4" || t == "r" ? 4 : t == "m" ? 16 : 0;
        for (int k = 0; k < floats; k++) {
            v.push_back(f32());
        }
        if (t == "i") {
            v.push_back(std::to_string((int32_t)u32())); // signed: the -1 that ends a face
        } else if (t == "s") {
            // an enum or a bit mask: its words
            std::string w;
            for (char c : str() + " ") {
                if (std::isalnum((unsigned char)c) || c == '_') {
                    w += c;
                } else if (!w.empty()) {
                    v.push_back(w);
                    w.clear();
                }
            }
        }
    }
    void value(IvNode &n, const std::string &field, const std::string &type, int depth) {
        std::vector<std::string> &v = n.fields[field];
        if (type == "node") {
            n.fields.erase(field);
            n.nodeFields[field] = node(depth + 1);
        } else if (type == "img") {
            const uint32_t w = u32(), h = u32(), c = u32();
            v = {std::to_string(w), std::to_string(h), std::to_string(c)};
            const size_t bytes = (size_t)w * h * c;
            if (c > 4 || bytes > d.size() - std::min(pos, d.size())) {
                error = "an image out of the file";
                return;
            }
            for (size_t i = 0; i < (size_t)w * h; i++) {
                uint32_t px = 0;
                for (uint32_t k = 0; k < c; k++) {
                    px = px << 8 | (unsigned char)d[pos + i * c + k];
                }
                v.push_back(std::to_string(px));
            }
            pos += (bytes + 3) & ~(size_t)3;
        } else if (type == "s" && field == "string" && n.type == "Info") {
            v.push_back(str());
        } else if (type[0] == 'M') {
            const uint32_t count = u32();
            if (count > d.size()) {
                error = "a list out of the file";
                return;
            }
            const std::string one1 = type.substr(1);
            for (uint32_t k = 0; k < count && error.empty(); k++) {
                if (one1 == "s") {
                    v.push_back(str());
                } else {
                    one(one1, v);
                }
            }
        } else if (type == "s" && (field == "filename" || field == "name" || field == "label")) {
            v.push_back(str());
        } else {
            one(type, v);
        }
    }
    IvNodeP node(int depth = 0) {
        if (depth > 200) {
            error = "nodes nested too deep";
            return nullptr;
        }
        std::string t = str();
        if (!error.empty() || t == "NULL") {
            return nullptr;
        }
        if (t == "USE") {
            auto it = defs.find(str());
            return it == defs.end() ? nullptr : it->second;
        }
        auto n = std::make_shared<IvNode>();
        if (t == "DEF") {
            n->name = str();
            t = str();
            defs[n->name] = n;
        }
        n->type = t;
        const uint32_t flags = v21 ? u32() : 0;
        const uint32_t fields = u32();
        if (fields > 0xff) {
            error = t + ": a node of an extension (its fields described) is not read";
            return nullptr;
        }
        for (uint32_t k = 0; k < fields && error.empty(); k++) {
            const std::string f = str();
            const std::string type = fieldType(t, f);
            if (type.empty()) {
                error = "the field " + f + " of " + t + " is not known";
                return nullptr;
            }
            value(*n, f, type, depth);
            if (v21) {
                u32(); // the flags of the field
            }
        }
        static const std::set<std::string> groups = {"Separator", "Group", "TransformSeparator", "Switch", "LOD", "LevelOfDetail", "Array", "MultipleCopy", "Blinker", "Selection", "WWWAnchor"};
        if (error.empty() && ((flags & 2) || (!v21 && groups.count(t)))) {
            const uint32_t count = u32();
            for (uint32_t k = 0; k < count && error.empty(); k++) {
                if (IvNodeP c = node(depth + 1)) {
                    n->children.push_back(c);
                }
            }
        }
        return error.empty() ? n : nullptr;
    }
};

// the nodes at the top of a file, ASCII or binary
bool parseInventor(const std::string &text, std::vector<IvNodeP> &roots, std::string &error) {
    const size_t eol = text.find('\n');
    const std::string header = text.substr(0, eol);
    if (header.compare(0, 10, "#Inventor ") != 0 && header.compare(0, 6, "#VRML ") != 0) {
        error = "not an Inventor file";
        return false;
    }
    if (header.find("binary") != std::string::npos) {
        BinaryReader b{text, eol == std::string::npos ? text.size() : eol + 1, std::strtof(header.c_str() + 11, nullptr) > 2.05f, {}, {}};
        while (b.pos + 4 <= text.size()) {
            IvNodeP n = b.node();
            if (!b.error.empty()) {
                error = b.error;
                return false;
            }
            if (n) {
                roots.push_back(n);
            }
        }
        return true;
    }
    Parser p;
    p.tokenize(eol == std::string::npos ? std::string() : text.substr(eol));
    while (p.pos < p.tokens.size()) {
        IvNodeP n = p.node();
        if (!n) {
            error = p.error.empty() ? "a node expected" : p.error;
            return false;
        }
        roots.push_back(n);
    }
    return true;
}

// the transforms of Inventor
Mat4 axisAngle(const std::vector<float> &r) {
    if (r.size() < 4 || (r[0] == 0 && r[1] == 0 && r[2] == 0)) {
        return Mat4(1.0f);
    }
    return rotate(r[3], Vec3(r[0], r[1], r[2]));
}

Mat4 transformOf(const IvNode &n) {
    const std::string &t = n.type;
    if (t == "Translation") {
        return translate(n.vec3("translation", Vec3(0.0f)));
    }
    if (t == "Rotation") {
        return axisAngle(n.floats("rotation"));
    }
    if (t == "Scale") {
        return scale(n.vec3("scaleFactor", Vec3(1.0f)));
    }
    if (t == "RotationXYZ") {
        const std::string axis = n.word("axis", "X");
        const Vec3 a = axis == "Y" ? Vec3(0, 1, 0) : axis == "Z" ? Vec3(0, 0, 1) : Vec3(1, 0, 0);
        return rotate(n.number("angle", 0), a);
    }
    if (t == "MatrixTransform") {
        const auto v = n.floats("matrix");
        Mat4 m(1.0f);
        if (v.size() >= 16) {
            float *o = &m[0][0];
            for (int k = 0; k < 16; k++) {
                o[k] = v[k];
            }
        }
        return m;
    }
    if (t == "Units") {
        static const std::map<std::string, float> meters = {{"METERS", 1}, {"CENTIMETERS", 0.01f}, {"MILLIMETERS", 0.001f}, {"MICROMETERS", 1e-6f}, {"MICRONS", 1e-6f}, {"NANOMETERS", 1e-9f}, {"ANGSTROMS", 1e-10f}, {"KILOMETERS", 1000}, {"FEET", 0.3048f}, {"INCHES", 0.0254f}, {"POINTS", 0.0254f / 72}, {"YARDS", 0.9144f}, {"MILES", 1609.344f}, {"NAUTICAL_MILES", 1852}};
        auto it = meters.find(n.word("units", "METERS"));
        const float k = it == meters.end() ? 1 : it->second;
        return scale({k, k, k});
    }
    // Transform: T C R SO S SO^-1 C^-1
    const Vec3 c = n.vec3("center", Vec3(0.0f));
    const Mat4 so = axisAngle(n.floats("scaleOrientation"));
    return translate(n.vec3("translation", Vec3(0.0f))) * translate(c) * axisAngle(n.floats("rotation")) * so * scale(n.vec3("scaleFactor", Vec3(1.0f))) * glm::inverse(so) * translate(-c);
}

bool isTransform(const std::string &t) {
    return t == "Transform" || t == "Translation" || t == "Rotation" || t == "Scale" || t == "RotationXYZ" || t == "MatrixTransform" || t == "Units";
}

struct State {
    int node = 0;
    // Material
    std::vector<Vec3> diffuse{Vec3(0.8f)};
    Vec3 ambient{0.2f};
    Vec3 specular{0.0f};
    Vec3 emissive{0.0f};
    float shininess = 0.2f;
    float transparency = 0;
    std::string materialBinding = "OVERALL";
    std::string normalBinding = "DEFAULT";
    bool baseColor = false; // LightModel BASE_COLOR: unlit
    std::vector<Vec3> coords;
    std::vector<float> weights; // of Coordinate4 (the rational NURBS), 1 for Coordinate3
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    int image = -1;
    // the texture coordinates made by the state: none, TextureCoordinatePlane (s and t along two directions of the
    // object), TextureCoordinateEnvironment (a sphere map)
    enum class TexGen {
        NONE,
        PLANE,
        ENVIRONMENT
    } texGen = TexGen::NONE;
    Vec3 directionS{1, 0, 0};
    Vec3 directionT{0, 1, 0};
    bool clockwise = false;
    bool solid = false; // COUNTERCLOCKWISE or CLOCKWISE and SOLID: the back faces culled
    float crease = 0;   // radians
    float complexity = 0.5f;
    bool invisible = false;
};

uint32_t packColor(Vec3 c, float alpha) {
    auto b = [](float v) {
        return (uint32_t)std::lround(std::fmin(std::fmax(v, 0.0f), 1.0f) * 255);
    };
    return b(c.x) | b(c.y) << 8 | b(c.z) << 16 | b(alpha) << 24;
}

struct Builder {
    Model &model;
    std::string dir;
    std::map<std::string, int> materials;
    std::map<std::string, int> images;
    std::map<const IvNode *, int> inlineImages; // the images in the file, by their node (one node, USE many times)
    int files = 0;

    int newNode(int parent, const std::string &name, const Mat4 &local = Mat4(1.0f)) {
        Node n;
        n.name = name;
        n.local = local;
        const int i = (int)model.nodes.size();
        model.nodes.push_back(n);
        model.nodes[parent].children.push_back(i);
        return i;
    }

    int material(const State &s, bool colors) {
        char key[512];
        const Vec3 d = colors ? Vec3(1.0f) : s.diffuse[0];
        std::snprintf(key, sizeof key, "%g %g %g|%g %g %g|%g %g %g|%g %g %g|%g %g|%d %d %d %d %d", d.x, d.y, d.z, s.ambient.x, s.ambient.y, s.ambient.z, s.specular.x, s.specular.y, s.specular.z, s.emissive.x, s.emissive.y, s.emissive.z, s.shininess, s.transparency, s.baseColor, s.image, s.solid, colors, (int)s.texGen);
        auto it = materials.find(key);
        if (it != materials.end()) {
            return it->second;
        }
        Material m;
        m.name = "material " + std::to_string(model.materials.size());
        m.diffuse = Vec4(d, 1 - s.transparency);
        m.ambient = s.ambient;
        m.specular = s.specular;
        m.emissive = s.emissive;
        m.shininess = std::fmax(s.shininess * 128, 1.0f);
        m.shading = s.baseColor ? Shading::UNLIT : Shading::PHONG;
        m.doubleSided = !s.solid;
        m.sphereMap = s.texGen == State::TexGen::ENVIRONMENT;
        m.vertexColors = colors;
        if (s.transparency > 0) {
            m.alpha = AlphaMode::BLEND;
        }
        if (s.image >= 0) {
            m.diffuseImage = s.image;
            m.textureModulatesEmission = true;
            const int ch = model.images[s.image].channels;
            if ((ch == 2 || ch == 4) && m.alpha == AlphaMode::NONE) {
                m.alpha = AlphaMode::MASK;
            }
        }
        const int i = (int)model.materials.size();
        model.materials.push_back(m);
        materials[key] = i;
        return i;
    }

    int texture(const IvNode &n) {
        const std::string file = n.word("filename");
        if (file.empty()) {
            auto it = inlineImages.find(&n);
            if (it != inlineImages.end()) {
                return it->second;
            }
        }
        Image img;
        if (!file.empty()) {
            auto it = images.find(file);
            if (it != images.end()) {
                return it->second;
            }
            const std::string found = findAsset(dir, file);
            std::string why;
            if (found.empty() || !loadImage(found, img, &why)) {
                std::fprintf(stderr, "r4: iv: texture %s not found\n", file.c_str());
                images[file] = -1;
                return -1;
            }
            img.name = file;
        } else {
            // image w h channels, then a number for each pixel, from the bottom left
            const auto v = n.field("image");
            if (!v || v->size() < 3) {
                return -1;
            }
            const auto px = n.ints("image");
            img.width = px[0];
            img.height = px[1];
            img.channels = px[2];
            if (img.width <= 0 || img.height <= 0 || img.channels < 1 || img.channels > 4 || (int)v->size() < 3 + img.width * img.height) {
                return -1;
            }
            for (int i = 0; i < img.width * img.height; i++) {
                const uint32_t p = (uint32_t)std::strtoul((*v)[3 + i].c_str(), nullptr, 0);
                for (int c = img.channels - 1; c >= 0; c--) {
                    img.pixels.push_back((uint8_t)(p >> (8 * c)));
                }
            }
            img.name = n.name.empty() ? "image" : n.name;
        }
        img.clampS = n.word("wrapS") == "CLAMP";
        img.clampT = n.word("wrapT") == "CLAMP";
        const int i = (int)model.images.size();
        model.images.push_back(std::move(img));
        if (!file.empty()) {
            images[file] = i;
        } else {
            inlineImages[&n] = i;
        }
        return i;
    }

    Mesh &newMesh(State &s, const std::string &name, bool colors, Primitive p = Primitive::TRIANGLES) {
        Mesh m;
        m.name = name;
        m.primitive = p;
        m.material = material(s, colors);
        model.nodes[s.node].meshes.push_back((int)model.meshes.size());
        model.meshes.push_back(std::move(m));
        return model.meshes.back();
    }

    int segments(const State &s) const {
        return std::max(3, (int)std::lround(6 + s.complexity * 30));
    }

    // a quad or a triangle fan of the primitives, counterclockwise seen from outside
    static void addFan(Mesh &m, const std::vector<Vertex> &v) {
        const uint32_t base = (uint32_t)m.vertices.size();
        m.vertices.insert(m.vertices.end(), v.begin(), v.end());
        for (uint32_t i = 1; i + 1 < v.size(); i++) {
            m.indices.insert(m.indices.end(), {base, base + i, base + i + 1});
        }
    }
    static Vertex vtx(Vec3 p, Vec3 n, Vec2 uv) {
        Vertex v;
        v.position = p;
        v.normal = n;
        v.uv = uv;
        return v;
    }

    void cube(State &s, const IvNode &n) {
        const Vec3 h = Vec3(n.number("width", 2), n.number("height", 2), n.number("depth", 2)) * 0.5f;
        Mesh &m = newMesh(s, n.name.empty() ? "Cube" : n.name, false);
        const Vec3 axes[6] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
        for (const Vec3 &f : axes) {
            // u and v across the face, u x v = f
            const Vec3 uu = f.y != 0 ? Vec3(1, 0, 0) : normalize(cross(Vec3(0, 1, 0), f));
            const Vec3 vv = cross(f, uu);
            const Vec3 c = f * h;
            const Vec3 du = uu * h;
            const Vec3 dv = vv * h;
            addFan(m, {vtx(c - du - dv, f, {0, 0}), vtx(c + du - dv, f, {1, 0}), vtx(c + du + dv, f, {1, 1}), vtx(c - du + dv, f, {0, 1})});
        }
    }

    void sphere(State &s, const IvNode &n) {
        const float r = n.number("radius", 1);
        const int seg = segments(s);
        const int rings = std::max(2, seg / 2);
        Mesh &m = newMesh(s, n.name.empty() ? "Sphere" : n.name, false);
        for (int j = 0; j <= rings; j++) {
            const float t = kPi * j / rings; // from the top
            for (int i = 0; i <= seg; i++) {
                const float a = 2 * kPi * i / seg;
                const Vec3 d(-std::sin(t) * std::sin(a), std::cos(t), -std::sin(t) * std::cos(a));
                m.vertices.push_back(vtx(d * r, d, {(float)i / seg, 1 - (float)j / rings}));
            }
        }
        for (int j = 0; j < rings; j++) {
            for (int i = 0; i < seg; i++) {
                const uint32_t a = j * (seg + 1) + i;
                const uint32_t b = a + seg + 1;
                m.indices.insert(m.indices.end(), {a, b, b + 1, a, b + 1, a + 1});
            }
        }
    }

    // Cylinder (top radius = bottom radius) and Cone (top radius 0), about Y, centered
    void round(State &s, const IvNode &n, bool cone) {
        const float r = n.number(cone ? "bottomRadius" : "radius", 1);
        const float h = n.number("height", 2) * 0.5f;
        const bool all = !n.field("parts") || n.hasWord("parts", "ALL");
        const bool sides = all || n.hasWord("parts", "SIDES");
        const bool top = !cone && (all || n.hasWord("parts", "TOP"));
        const bool bottom = all || n.hasWord("parts", "BOTTOM");
        const int seg = segments(s);
        Mesh &m = newMesh(s, n.name.empty() ? (cone ? "Cone" : "Cylinder") : n.name, false);
        auto dir = [&](int i) {
            const float a = 2 * kPi * i / seg;
            return Vec3(-std::sin(a), 0, -std::cos(a));
        };
        if (sides) {
            const float slope = cone ? r / (2 * h) : 0;
            for (int i = 0; i < seg; i++) {
                const Vec3 d0 = dir(i), d1 = dir(i + 1);
                const Vec3 n0 = normalize(d0 + Vec3(0, slope, 0)), n1 = normalize(d1 + Vec3(0, slope, 0));
                const float u0 = (float)i / seg, u1 = (float)(i + 1) / seg;
                const float rt = cone ? 0 : r;
                addFan(m, {vtx(d0 * r - Vec3(0, h, 0), n0, {u0, 0}), vtx(d1 * r - Vec3(0, h, 0), n1, {u1, 0}), vtx(d1 * rt + Vec3(0, h, 0), n1, {u1, 1}), vtx(d0 * rt + Vec3(0, h, 0), n0, {u0, 1})});
            }
        }
        for (int end = 0; end < 2; end++) {
            if ((end == 0 && !top) || (end == 1 && !bottom)) {
                continue;
            }
            const float y = end == 0 ? h : -h;
            const Vec3 nn(0, end == 0 ? 1.0f : -1.0f, 0);
            std::vector<Vertex> fan;
            for (int i = 0; i < seg; i++) {
                const int k = end == 0 ? i : seg - i;
                const Vec3 d = dir(k);
                fan.push_back(vtx(d * r + Vec3(0, y, 0), nn, {0.5f + 0.5f * d.x, 0.5f - 0.5f * d.z * (end == 0 ? 1.0f : -1.0f)}));
            }
            addFan(m, fan);
        }
    }

    // the faces of the vertex shapes: each face a list of corners, a corner its place in the index list (or the running count)
    struct Corner {
        int coord;
        int corner; // the index of the corner in the shape
    };

    void faces(State &s, const IvNode &n, const std::vector<std::vector<Corner>> &polys, bool indexed) {
        if (polys.empty()) {
            return;
        }
        const auto materialIndex = n.ints("materialIndex");
        const auto normalIndex = n.ints("normalIndex");
        const auto uvIndex = n.ints("textureCoordIndex");
        std::string mb = s.materialBinding;
        if (mb == "DEFAULT") {
            mb = "OVERALL";
        }
        if (mb == "PER_PART") {
            mb = "PER_FACE";
        } else if (mb == "PER_PART_INDEXED") {
            mb = "PER_FACE_INDEXED";
        }
        std::string nb = s.normalBinding;
        if (nb == "DEFAULT") {
            nb = indexed ? "PER_VERTEX_INDEXED" : "PER_VERTEX";
        }
        if (!indexed) {
            if (mb == "PER_FACE_INDEXED") {
                mb = "PER_FACE";
            } else if (mb == "PER_VERTEX_INDEXED") {
                mb = "PER_VERTEX";
            }
            if (nb == "PER_FACE_INDEXED") {
                nb = "PER_FACE";
            } else if (nb == "PER_VERTEX_INDEXED") {
                nb = "PER_VERTEX";
            }
        }
        const bool colors = mb != "OVERALL" && s.diffuse.size() > 1;
        const bool haveNormals = !s.normals.empty();
        // the texture coordinates of a shape without them: the box of the shape, s along its longest side, t the next one
        Vec3 lo(1e30f), hi(-1e30f);
        for (const auto &poly : polys) {
            for (const Corner &c : poly) {
                lo = min(lo, s.coords[c.coord]);
                hi = max(hi, s.coords[c.coord]);
            }
        }
        const Vec3 size = hi - lo;
        const int sa = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const int ta = sa == 0 ? (size.y >= size.z ? 1 : 2) : sa == 1 ? (size.x >= size.z ? 0 : 2) : (size.x >= size.y ? 0 : 1);
        const float longest = std::fmax(size[sa], 1e-12f);

        Mesh &m = newMesh(s, n.name.empty() ? n.type : n.name, colors);
        auto pick = [](const std::vector<int> &idx, int at, int def) {
            return at >= 0 && at < (int)idx.size() ? idx[at] : def;
        };
        int running = 0;
        for (size_t f = 0; f < polys.size(); f++) {
            const auto &poly = polys[f];
            std::vector<Vec3> points;
            for (const Corner &c : poly) {
                points.push_back(s.coords[c.coord]);
            }
            Vec3 face(0.0f);
            for (size_t i = 0; i < points.size(); i++) {
                const Vec3 &u = points[i];
                const Vec3 &w = points[(i + 1) % points.size()];
                face += Vec3((u.y - w.y) * (u.z + w.z), (u.z - w.z) * (u.x + w.x), (u.x - w.x) * (u.y + w.y));
            }
            if (points.size() < 3 || length(face) < 1e-20f) {
                running += (int)poly.size();
                continue;
            }
            face = normalize(face);
            const uint32_t base = (uint32_t)m.vertices.size();
            for (size_t k = 0; k < poly.size(); k++) {
                const Corner &c = poly[k];
                Vertex v;
                v.position = s.coords[c.coord];
                v.normal = s.clockwise ? -face : face;
                if (haveNormals) {
                    int ni = 0;
                    if (nb == "PER_VERTEX_INDEXED") {
                        ni = normalIndex.empty() ? c.coord : pick(normalIndex, c.corner, 0);
                    } else if (nb == "PER_VERTEX") {
                        ni = running + (int)k;
                    } else if (nb == "PER_FACE") {
                        ni = (int)f;
                    } else if (nb == "PER_FACE_INDEXED") {
                        ni = pick(normalIndex, (int)f, 0);
                    }
                    if (ni >= 0 && ni < (int)s.normals.size()) {
                        v.normal = normalize(s.normals[ni]);
                    }
                }
                if (colors) {
                    int ci = 0;
                    if (mb == "PER_VERTEX_INDEXED") {
                        ci = materialIndex.empty() ? c.coord : pick(materialIndex, c.corner, 0);
                    } else if (mb == "PER_VERTEX") {
                        ci = running + (int)k;
                    } else if (mb == "PER_FACE") {
                        ci = (int)f;
                    } else if (mb == "PER_FACE_INDEXED") {
                        ci = pick(materialIndex, (int)f, 0);
                    }
                    ci = std::min(std::max(ci, 0), (int)s.diffuse.size() - 1);
                    v.color = packColor(s.diffuse[ci], 1 - s.transparency);
                }
                if (!s.uvs.empty()) {
                    const int ti = indexed ? (uvIndex.empty() ? c.coord : pick(uvIndex, c.corner, 0)) : running + (int)k;
                    if (ti >= 0 && ti < (int)s.uvs.size()) {
                        v.uv = s.uvs[ti];
                    }
                } else {
                    v.uv = Vec2((v.position[sa] - lo[sa]) / longest, (v.position[ta] - lo[ta]) / longest);
                }
                m.vertices.push_back(v);
            }
            std::vector<int> tri = points.size() == 3 ? std::vector<int>{0, 1, 2} : earTriangles(points, face);
            for (size_t t = 0; t + 2 < tri.size(); t += 3) {
                if (s.clockwise) {
                    std::swap(tri[t + 1], tri[t + 2]);
                }
                m.indices.insert(m.indices.end(), {base + tri[t], base + tri[t + 1], base + tri[t + 2]});
            }
            running += (int)poly.size();
        }
        if (!haveNormals) {
            m.computeNormals(degrees(s.crease));
        }
        if (m.indices.empty()) {
            model.nodes[s.node].meshes.pop_back();
            model.meshes.pop_back();
        }
    }

    bool validCoord(const State &s, int i) const {
        return i >= 0 && i < (int)s.coords.size();
    }

    // the polygons of an index list cut by -1; strips: each strip as its triangles
    std::vector<std::vector<Corner>> indexed(const State &s, const std::vector<int> &idx, bool strips) {
        std::vector<std::vector<Corner>> out;
        std::vector<Corner> cur;
        auto flush = [&]() {
            if (strips) {
                for (size_t i = 2; i < cur.size(); i++) {
                    if (i % 2 == 0) {
                        out.push_back({cur[i - 2], cur[i - 1], cur[i]});
                    } else {
                        out.push_back({cur[i - 1], cur[i - 2], cur[i]});
                    }
                }
            } else if (cur.size() >= 3) {
                out.push_back(cur);
            }
            cur.clear();
        };
        for (int k = 0; k < (int)idx.size(); k++) {
            if (idx[k] < 0) {
                flush();
            } else if (validCoord(s, idx[k])) {
                cur.push_back({idx[k], k});
            }
        }
        flush();
        return out;
    }

    void lines(State &s, const IvNode &n, const std::vector<std::vector<int>> &polylines) {
        Mesh &m = newMesh(s, n.name.empty() ? n.type : n.name, false, Primitive::LINES);
        for (const auto &pl : polylines) {
            for (size_t i = 0; i + 1 < pl.size(); i++) {
                for (int c : {pl[i], pl[i + 1]}) {
                    m.indices.push_back((uint32_t)m.vertices.size());
                    m.vertices.push_back(vtx(s.coords[c], Vec3(0, 1, 0), {0, 0}));
                }
            }
        }
    }

    // the vertices of a shape in its VertexProperty (Inventor 2.1): they replace those of the state
    void shape(State &s, const IvNode &n) {
        const size_t first = model.meshes.size();
        shapeWithVertices(s, n);
        if (s.texGen == State::TexGen::PLANE) {
            for (size_t m = first; m < model.meshes.size(); m++) {
                for (Vertex &v : model.meshes[m].vertices) {
                    v.uv = Vec2(dot(v.position, s.directionS), dot(v.position, s.directionT));
                }
            }
        }
    }

    void shapeWithVertices(State &s, const IvNode &n) {
        const IvNode *vp = n.nodeField("vertexProperty");
        if (!vp) {
            shapeOf(s, n);
            return;
        }
        State v = s;
        const auto p = vp->floats("vertex");
        if (p.size() >= 3) {
            v.coords.clear();
            for (size_t i = 0; i + 3 <= p.size(); i += 3) {
                v.coords.push_back({p[i], p[i + 1], p[i + 2]});
            }
        }
        const auto nn = vp->floats("normal");
        if (nn.size() >= 3) {
            v.normals.clear();
            for (size_t i = 0; i + 3 <= nn.size(); i += 3) {
                v.normals.push_back({nn[i], nn[i + 1], nn[i + 2]});
            }
        }
        const auto uv = vp->floats("texCoord");
        if (uv.size() >= 2) {
            v.uvs.clear();
            for (size_t i = 0; i + 2 <= uv.size(); i += 2) {
                v.uvs.push_back({uv[i], uv[i + 1]});
            }
        }
        if (const auto *rgba = vp->field("orderedRGBA"); rgba && !rgba->empty()) {
            v.diffuse.clear();
            for (const std::string &w : *rgba) {
                const uint32_t c = (uint32_t)std::strtoul(w.c_str(), nullptr, 0);
                v.diffuse.push_back(Vec3((float)(c >> 24), (float)(c >> 16 & 255), (float)(c >> 8 & 255)) / 255.0f);
            }
            const uint32_t c0 = (uint32_t)std::strtoul((*rgba)[0].c_str(), nullptr, 0);
            v.transparency = 1 - (float)(c0 & 255) / 255.0f;
        }
        v.materialBinding = vp->word("materialBinding", "OVERALL");
        v.normalBinding = vp->word("normalBinding", "PER_VERTEX_INDEXED");
        shapeOf(v, n);
    }

    void shapeOf(State &s, const IvNode &n) {
        const std::string &t = n.type;
        if (t == "Cube") {
            cube(s, n);
        } else if (t == "Sphere") {
            sphere(s, n);
        } else if (t == "Cylinder" || t == "Cone") {
            round(s, n, t == "Cone");
        } else if (t == "IndexedFaceSet" || t == "IndexedTriangleStripSet") {
            faces(s, n, indexed(s, n.ints("coordIndex"), t == "IndexedTriangleStripSet"), true);
        } else if (t == "FaceSet" || t == "TriangleStripSet") {
            int at = (int)n.number("startIndex", 0);
            auto counts = n.ints("numVertices");
            if (counts.empty()) {
                counts.push_back(-1);
            }
            std::vector<std::vector<Corner>> polys;
            int corner = 0;
            for (int c : counts) {
                if (c < 0) {
                    c = (int)s.coords.size() - at;
                }
                std::vector<Corner> poly;
                for (int k = 0; k < c && validCoord(s, at); k++, at++) {
                    poly.push_back({at, corner++});
                }
                if (t == "TriangleStripSet") {
                    for (size_t i = 2; i < poly.size(); i++) {
                        polys.push_back(i % 2 == 0 ? std::vector<Corner>{poly[i - 2], poly[i - 1], poly[i]} : std::vector<Corner>{poly[i - 1], poly[i - 2], poly[i]});
                    }
                } else if (poly.size() >= 3) {
                    polys.push_back(poly);
                }
            }
            faces(s, n, polys, false);
        } else if (t == "QuadMesh") {
            const int at = (int)n.number("startIndex", 0);
            const int cols = (int)n.number("verticesPerRow", 0);
            const int rows = (int)n.number("verticesPerColumn", 0);
            std::vector<std::vector<Corner>> polys;
            for (int r = 0; r + 1 < rows; r++) {
                for (int c = 0; c + 1 < cols; c++) {
                    const int a = at + r * cols + c;
                    if (validCoord(s, a + cols + 1)) {
                        polys.push_back({{a, a - at}, {a + cols, a + cols - at}, {a + cols + 1, a + cols + 1 - at}, {a + 1, a + 1 - at}});
                    }
                }
            }
            faces(s, n, polys, false);
        } else if (t == "IndexedLineSet") {
            std::vector<std::vector<int>> pls(1);
            for (int i : n.ints("coordIndex")) {
                if (i < 0) {
                    pls.emplace_back();
                } else if (validCoord(s, i)) {
                    pls.back().push_back(i);
                }
            }
            lines(s, n, pls);
        } else if (t == "LineSet") {
            int at = (int)n.number("startIndex", 0);
            auto counts = n.ints("numVertices");
            if (counts.empty()) {
                counts.push_back((int)s.coords.size() - at);
            }
            std::vector<std::vector<int>> pls;
            for (int c : counts) {
                pls.emplace_back();
                for (int k = 0; k < c && validCoord(s, at); k++) {
                    pls.back().push_back(at++);
                }
            }
            lines(s, n, pls);
        } else if (t == "NurbsSurface") {
            nurbsSurface(s, n);
        } else if (t == "NurbsCurve") {
            nurbsCurve(s, n);
        } else if (t == "PointSet") {
            const int at = (int)n.number("startIndex", 0);
            int count = (int)n.number("numPoints", -1);
            if (count < 0) {
                count = (int)s.coords.size() - at;
            }
            Mesh &m = newMesh(s, n.name.empty() ? t : n.name, false, Primitive::POINTS);
            for (int k = at; k < at + count && validCoord(s, k); k++) {
                m.indices.push_back((uint32_t)m.vertices.size());
                m.vertices.push_back(vtx(s.coords[k], Vec3(0, 1, 0), {0, 0}));
            }
        }
    }

    // the B-spline basis function i of the order (degree + 1) at u
    static double basis(const std::vector<float> &knots, int order, int i, double u) {
        std::vector<double> N(order);
        for (int j = 0; j < order; j++) {
            const double a = knots[i + j], b = knots[i + j + 1];
            N[j] = (u >= a && u < b) || (u == knots.back() && u > a && u <= b) ? 1 : 0;
        }
        for (int k = 2; k <= order; k++) {
            for (int j = 0; j + k - 1 < order; j++) {
                const double d1 = knots[i + j + k - 1] - knots[i + j];
                const double d2 = knots[i + j + k] - knots[i + j + 1];
                N[j] = (d1 > 0 ? (u - knots[i + j]) / d1 * N[j] : 0) + (d2 > 0 ? (knots[i + j + k] - u) / d2 * N[j + 1] : 0);
            }
        }
        return N[0];
    }

    // the knots of a NURBS along one direction: its order (degree + 1) and its range
    struct Spline {
        std::vector<float> knots;
        int count = 0;
        int order = 0;
        double start = 0, end = 0;
        Spline(std::vector<float> k, int n) : knots(std::move(k)), count(n) {
            order = (int)knots.size() - n;
            if (order >= 1 && n >= order) {
                start = knots[order - 1];
                end = knots[n];
            }
        }
        bool valid() const {
            return count > 0 && order >= 1 && count >= order && end > start;
        }
        std::vector<double> at(double u) const {
            std::vector<double> b(count);
            for (int i = 0; i < count; i++) {
                b[i] = basis(knots, order, i, u);
            }
            return b;
        }
    };

    // NurbsSurface: the points of Coordinate3 or Coordinate4 (rational), numVControlPoints rows of numUControlPoints; a grid
    // of triangles (the trimming profiles are not applied)
    void nurbsSurface(State &s, const IvNode &n) {
        const int nu = (int)n.number("numUControlPoints", 0);
        const int nv = (int)n.number("numVControlPoints", 0);
        const Spline su(n.floats("uKnotVector"), nu), sv(n.floats("vKnotVector"), nv);
        if (!su.valid() || !sv.valid() || nu * nv > (int)s.coords.size()) {
            return;
        }
        const int per = std::max(2, (int)std::lround(4 + 12 * s.complexity));
        const int UN = std::min(200, (nu - su.order + 1) * per), VN = std::min(200, (nv - sv.order + 1) * per);
        std::vector<Vec3> grid((size_t)(UN + 1) * (VN + 1));
        for (int b = 0; b <= VN; b++) {
            const auto bv = sv.at(sv.start + (sv.end - sv.start) * b / VN);
            for (int a = 0; a <= UN; a++) {
                const auto bu = su.at(su.start + (su.end - su.start) * a / UN);
                glm::dvec3 p(0.0);
                double w = 0;
                for (int j = 0; j < nv; j++) {
                    for (int i = 0; i < nu; i++) {
                        const double k = bu[i] * bv[j];
                        if (k != 0) {
                            const int c = j * nu + i;
                            const double wc = c < (int)s.weights.size() ? s.weights[c] : 1;
                            p += k * wc * glm::dvec3(s.coords[c]);
                            w += k * wc;
                        }
                    }
                }
                grid[(size_t)b * (UN + 1) + a] = Vec3(w != 0 ? p / w : p);
            }
        }
        auto at = [&](int a, int b) {
            return grid[(size_t)b * (UN + 1) + a];
        };
        Mesh &m = newMesh(s, n.name.empty() ? n.type : n.name, false);
        for (int b = 0; b <= VN; b++) {
            for (int a = 0; a <= UN; a++) {
                const Vec3 du = at(std::min(a + 1, UN), b) - at(std::max(a - 1, 0), b);
                const Vec3 dv = at(a, std::min(b + 1, VN)) - at(a, std::max(b - 1, 0));
                const Vec3 nn = cross(du, dv);
                m.vertices.push_back(vtx(at(a, b), length(nn) > 1e-12f ? normalize(nn) : Vec3(0, 1, 0), {(float)a / UN, (float)b / VN}));
            }
        }
        for (int b = 0; b < VN; b++) {
            for (int a = 0; a < UN; a++) {
                const uint32_t i0 = b * (UN + 1) + a, i1 = i0 + 1, i2 = i0 + UN + 1, i3 = i2 + 1;
                m.indices.insert(m.indices.end(), {i0, i1, i3, i0, i3, i2});
            }
        }
    }

    // NurbsCurve: lines through its points
    void nurbsCurve(State &s, const IvNode &n) {
        const int nc = (int)n.number("numControlPoints", 0);
        const Spline sp(n.floats("knotVector"), nc);
        if (!sp.valid() || nc > (int)s.coords.size()) {
            return;
        }
        const int N = std::min(400, (nc - sp.order + 1) * std::max(2, (int)std::lround(4 + 12 * s.complexity)));
        Mesh &m = newMesh(s, n.name.empty() ? n.type : n.name, false, Primitive::LINES);
        Vec3 last(0.0f);
        for (int a = 0; a <= N; a++) {
            const auto b = sp.at(sp.start + (sp.end - sp.start) * a / N);
            glm::dvec3 p(0.0);
            double w = 0;
            for (int i = 0; i < nc; i++) {
                const double wc = i < (int)s.weights.size() ? s.weights[i] : 1;
                p += b[i] * wc * glm::dvec3(s.coords[i]);
                w += b[i] * wc;
            }
            const Vec3 q(w != 0 ? p / w : p);
            if (a > 0) {
                for (const Vec3 &e : {last, q}) {
                    m.indices.push_back((uint32_t)m.vertices.size());
                    m.vertices.push_back(vtx(e, Vec3(0, 1, 0), {0, 0}));
                }
            }
            last = q;
        }
    }

    bool isShape(const std::string &t) const {
        return t == "Cube" || t == "Sphere" || t == "Cylinder" || t == "Cone" || t == "IndexedFaceSet" || t == "IndexedTriangleStripSet" || t == "FaceSet" || t == "TriangleStripSet" || t == "QuadMesh" || t == "IndexedLineSet" || t == "LineSet" || t == "PointSet" || t == "NurbsSurface" || t == "NurbsCurve";
    }

    void children(State &s, const IvNode &n, int depth) {
        for (const IvNodeP &c : n.children) {
            if (c) {
                traverse(s, *c, depth + 1);
            }
        }
    }

    // a group whose children each go under a node of their own (Switch, LOD), each with the state at the group
    void separateChildren(const State &s, const IvNode &n, int node, int depth) {
        for (const IvNodeP &c : n.children) {
            if (c) {
                State inner = s;
                inner.node = newNode(node, c->name.empty() ? c->type : c->name);
                traverse(inner, *c, depth + 1);
            }
        }
    }

    void traverse(State &s, const IvNode &n, int depth) {
        if (depth > 200) {
            return;
        }
        const std::string &t = n.type;
        if (t == "Separator" || t == "TransformSeparator") {
            State inner = s;
            inner.node = newNode(s.node, n.name.empty() ? t : n.name);
            children(inner, n, depth);
            if (t == "TransformSeparator") {
                const int node = s.node;
                s = inner;
                s.node = node;
            }
        } else if (t == "Switch" || t == "Blinker") {
            const int which = (int)n.number("whichChild", t == "Blinker" ? 0 : -1);
            const int node = newNode(s.node, n.name.empty() ? t : n.name);
            Node &sw = model.nodes[node];
            sw.kind = NodeKind::SWITCH;
            sw.switchValue = which == -3 ? -1 : which < 0 ? -2 : which;
            separateChildren(s, n, node, depth);
        } else if (t == "LOD") {
            const int node = newNode(s.node, n.name.empty() ? t : n.name);
            Node &lod = model.nodes[node];
            lod.kind = NodeKind::LOD;
            lod.lodRanges.push_back(0);
            for (float r : n.floats("range")) {
                lod.lodRanges.push_back(r);
            }
            while (lod.lodRanges.size() < n.children.size() + 1) {
                lod.lodRanges.push_back(1e30f);
            }
            lod.lodCenter = n.vec3("center", Vec3(0.0f));
            lod.hasLodCenter = true;
            separateChildren(s, n, node, depth);
        } else if (t == "LevelOfDetail") {
            const int node = newNode(s.node, n.name.empty() ? t : n.name);
            model.nodes[node].kind = NodeKind::SWITCH;
            model.nodes[node].switchValue = 0;
            separateChildren(s, n, node, depth);
        } else if (t == "Array" || t == "MultipleCopy") {
            const int node = newNode(s.node, n.name.empty() ? t : n.name);
            std::vector<Mat4> copies;
            if (t == "MultipleCopy") {
                const auto v = n.floats("matrix");
                for (size_t k = 0; k + 16 <= v.size(); k += 16) {
                    Mat4 m;
                    float *o = &m[0][0];
                    for (int i = 0; i < 16; i++) {
                        o[i] = v[k + i];
                    }
                    copies.push_back(m);
                }
            } else {
                const int n1 = std::max(1, (int)n.number("numElements1", 1));
                const int n2 = std::max(1, (int)n.number("numElements2", 1));
                const int n3 = std::max(1, (int)n.number("numElements3", 1));
                const Vec3 s1 = n.vec3("separation1", Vec3(1, 0, 0));
                const Vec3 s2 = n.vec3("separation2", Vec3(0, 1, 0));
                const Vec3 s3 = n.vec3("separation3", Vec3(0, 0, 1));
                const std::string origin = n.word("origin", "FIRST");
                const float k = origin == "CENTER" ? 0.5f : origin == "LAST" ? 1.0f : 0.0f;
                const Vec3 start = -(s1 * (float)(n1 - 1) + s2 * (float)(n2 - 1) + s3 * (float)(n3 - 1)) * k;
                for (int c = 0; c < n3; c++) {
                    for (int b = 0; b < n2; b++) {
                        for (int a = 0; a < n1; a++) {
                            copies.push_back(translate(start + s1 * (float)a + s2 * (float)b + s3 * (float)c));
                        }
                    }
                }
            }
            for (const Mat4 &m : copies) {
                State inner = s;
                inner.node = newNode(node, "copy", m);
                children(inner, n, depth);
            }
        } else if (t == "File") {
            const std::string name = n.word("name");
            const std::string path = findAsset(dir, name);
            std::ifstream in(path, std::ios::binary);
            std::vector<IvNodeP> roots;
            std::string why;
            std::stringstream text;
            if (!path.empty() && in && files <= 100) {
                text << in.rdbuf();
            }
            if (path.empty() || files > 100 || !parseInventor(text.str(), roots, why)) {
                std::fprintf(stderr, "r4: iv: file %s %s\n", name.c_str(), path.empty() ? "not found" : why.c_str());
                return;
            }
            files++;
            State inner = s;
            inner.node = newNode(s.node, name);
            for (const IvNodeP &c : roots) {
                traverse(inner, *c, depth + 1);
            }
        } else if (isTransform(t)) {
            s.node = newNode(s.node, n.name.empty() ? t : n.name, transformOf(n));
        } else if (t == "Rotor" || t == "Pendulum" || t == "Shuttle") {
            Animator a;
            const auto r0 = n.floats(t == "Rotor" ? "rotation" : "rotation0");
            const auto r1 = n.floats("rotation1");
            if (r0.size() >= 4) {
                a.axis0 = Vec3(r0[0], r0[1], r0[2]);
                a.angle0 = r0[3];
            }
            if (r1.size() >= 4) {
                a.axis1 = Vec3(r1[0], r1[1], r1[2]);
                a.angle1 = r1[3];
            }
            a.translation0 = n.vec3("translation0", Vec3(0.0f));
            a.translation1 = n.vec3("translation1", Vec3(0.0f));
            a.speed = n.number("speed", 1);
            a.kind = t == "Rotor" ? Animator::Kind::ROTOR : t == "Pendulum" ? Animator::Kind::PENDULUM : Animator::Kind::SHUTTLE;
            if (n.word("on", "TRUE") == "FALSE") {
                a.speed = 0;
            }
            s.node = newNode(s.node, n.name.empty() ? t : n.name);
            a.node = s.node;
            model.nodes[s.node].local = animatorMatrix(a, 0);
            model.animators.push_back(a);
        } else if (t == "Material") {
            std::vector<Vec3> d;
            const auto v = n.floats("diffuseColor");
            for (size_t k = 0; k + 3 <= v.size(); k += 3) {
                d.push_back({v[k], v[k + 1], v[k + 2]});
            }
            if (!d.empty()) {
                s.diffuse = d;
            }
            s.ambient = n.vec3("ambientColor", s.ambient);
            s.specular = n.vec3("specularColor", s.specular);
            s.emissive = n.vec3("emissiveColor", s.emissive);
            s.shininess = n.number("shininess", s.shininess);
            s.transparency = n.number("transparency", s.transparency);
        } else if (t == "BaseColor") {
            std::vector<Vec3> d;
            const auto v = n.floats("rgb");
            for (size_t k = 0; k + 3 <= v.size(); k += 3) {
                d.push_back({v[k], v[k + 1], v[k + 2]});
            }
            if (!d.empty()) {
                s.diffuse = d;
            }
        } else if (t == "MaterialBinding") {
            s.materialBinding = n.word("value", "DEFAULT");
        } else if (t == "NormalBinding") {
            s.normalBinding = n.word("value", "DEFAULT");
        } else if (t == "LightModel") {
            s.baseColor = n.word("model", "PHONG") == "BASE_COLOR";
        } else if (t == "ShapeHints") {
            const std::string order = n.word("vertexOrdering", "UNKNOWN_ORDERING");
            s.clockwise = order == "CLOCKWISE";
            s.solid = order != "UNKNOWN_ORDERING" && n.word("shapeType", "UNKNOWN_SHAPE_TYPE") == "SOLID";
            s.crease = n.number("creaseAngle", s.crease);
        } else if (t == "Complexity") {
            s.complexity = n.number("value", s.complexity);
        } else if (t == "DrawStyle") {
            s.invisible = n.word("style", "FILLED") == "INVISIBLE";
        } else if (t == "Coordinate3" || t == "Coordinate4") {
            const auto v = n.floats("point");
            const size_t k = t == "Coordinate3" ? 3 : 4;
            s.coords.clear();
            s.weights.clear();
            for (size_t i = 0; i + k <= v.size(); i += k) {
                const float w = k == 4 && v[i + 3] != 0 ? v[i + 3] : 1;
                s.coords.push_back(Vec3(v[i], v[i + 1], v[i + 2]) / w);
                s.weights.push_back(w);
            }
        } else if (t == "Normal") {
            const auto v = n.floats("vector");
            s.normals.clear();
            for (size_t i = 0; i + 3 <= v.size(); i += 3) {
                s.normals.push_back({v[i], v[i + 1], v[i + 2]});
            }
        } else if (t == "TextureCoordinatePlane") {
            s.texGen = State::TexGen::PLANE;
            s.directionS = n.vec3("directionS", Vec3(1, 0, 0));
            s.directionT = n.vec3("directionT", Vec3(0, 1, 0));
        } else if (t == "TextureCoordinateEnvironment") {
            s.texGen = State::TexGen::ENVIRONMENT;
        } else if (t == "TextureCoordinateDefault") {
            s.texGen = State::TexGen::NONE;
            s.uvs.clear();
        } else if (t == "TextureCoordinate2") {
            s.texGen = State::TexGen::NONE;
            const auto v = n.floats("point");
            s.uvs.clear();
            for (size_t i = 0; i + 2 <= v.size(); i += 2) {
                s.uvs.push_back({v[i], v[i + 1]});
            }
        } else if (t == "Texture2") {
            s.image = texture(n);
        } else if (isShape(t)) {
            if (!s.invisible) {
                shape(s, n);
            }
        } else {
            // Group, Selection, WWWAnchor... and the nodes not read: their children as a Group
            children(s, n, depth);
        }
    }
};

} // namespace

std::shared_ptr<Model> loadInventor(const std::string &path, std::string *error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) {
            *error = "cannot read " + path;
        }
        return nullptr;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();
    std::vector<IvNodeP> roots;
    std::string why;
    if (!parseInventor(text, roots, why)) {
        if (error) {
            *error = path + ": " + why;
        }
        return nullptr;
    }
    auto model = std::make_shared<Model>();
    model->source = path;
    Node root;
    root.name = path;
    root.local = axes::fromYUpMatrix();
    model->nodes.push_back(root);
    const size_t slash = path.find_last_of("/\\");
    Builder b{*model, slash == std::string::npos ? "" : path.substr(0, slash + 1), {}, {}, {}, 0};
    State state;
    for (const IvNodeP &n : roots) {
        b.traverse(state, *n, 0);
    }
    for (Mesh &m : model->meshes) {
        m.computeBounds();
    }
    if (model->meshes.empty()) {
        if (error) {
            *error = path + ": no shape";
        }
        return nullptr;
    }
    return model;
}

} // namespace r4::assets
