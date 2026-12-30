#include "repair_3ds.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace r4::assets {

namespace {

const size_t kHeader = 6;
const unsigned int kMain = 0x4D4D;
const unsigned int kEditor = 0x3D3D;
const unsigned int kObject = 0x4000;
const unsigned int kMesh = 0x4100;
const unsigned int kVertices = 0x4110;
const unsigned int kVertexFlags = 0x4111;
const unsigned int kFaces = 0x4120;
const unsigned int kFaceMaterial = 0x4130;
const unsigned int kTexCoords = 0x4140;
const unsigned int kMaterial = 0xAFFF;
const unsigned int kKeyframer = 0xB000;

unsigned int read16(const std::string &d, size_t at) {
    return (uint8_t)d[at] | (uint8_t)d[at + 1] << 8;
}

size_t read32(const std::string &d, size_t at) {
    return (size_t)read16(d, at) | (size_t)read16(d, at + 2) << 16;
}

bool onlyZeros(const std::string &d, size_t from) {
    return d.find_first_not_of('\0', from) == std::string::npos;
}

bool isMap(unsigned int id) {
    return id == 0xA200 || id == 0xA204 || id == 0xA210 || id == 0xA220 || id == 0xA230 || id == 0xA33A || id == 0xA33C || id == 0xA33D;
}

bool isTrack(unsigned int id) {
    return id >= 0xB001 && id <= 0xB007;
}

bool canContain(unsigned int parent, unsigned int id) {
    const unsigned int high = id >> 8;
    if (parent == kMain) {
        return id == 0x0002 || id == kEditor || id == kKeyframer;
    }
    if (parent == kEditor) {
        return id == 0x3D3E || id == 0x0100 || id == kMaterial || id == kObject || (high >= 0x11 && high <= 0x25) || high == 0x30 || high == 0x70;
    }
    if (parent == kObject) {
        return high >= 0x40 && high <= 0x47;
    }
    if (parent == kMesh || parent == kFaces) {
        return high == 0x41;
    }
    if (parent == kMaterial) {
        return high >= 0xA0 && high <= 0xA3;
    }
    if (isMap(parent)) {
        return high == 0xA3 || id == 0x0030 || id == 0x0031;
    }
    return (parent == kKeyframer || isTrack(parent)) && (high == 0xB0 || id == 0x7001);
}

// Finds again the CR of the sizes and of the counts: the value that makes the chunks fit.
class TextModeRepair {
public:
    // false: the file does not come from a transfer in text mode
    bool decode(const std::string &raw) {
        data.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); i++) {
            const bool pair = raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n';
            if (!pair && (raw[i] == '\r' || raw[i] == '\n')) {
                return false;
            }
            data.push_back(pair ? '\n' : raw[i]);
            lost_.push_back(pair);
            i += pair ? 1 : 0;
        }
        return data.size() < raw.size();
    }

    bool solve() {
        return data.size() >= kHeader && forEachValue(2, 4, [this]() {
                   const size_t size = read32(data, 2);
                   return size >= kHeader && size <= data.size() && onlyZeros(data, size) && chunks(kMain, kHeader, size);
               });
    }

    std::string data;

private:
    // tries the values of a field, until fits() is true
    template <class F> bool forEachValue(size_t at, size_t bytes, F fits) {
        for (unsigned int choice = 0; choice < 1u << bytes; choice++) {
            bool possible = true;
            for (size_t i = 0; i < bytes; i++) {
                const bool cr = (choice >> i & 1) != 0;
                possible = possible && (lost_[at + i] || !cr);
            }
            if (!possible) {
                continue;
            }
            for (size_t i = 0; i < bytes; i++) {
                if (lost_[at + i]) {
                    data[at + i] = (choice >> i & 1) != 0 ? '\r' : '\n';
                }
            }
            if (fits()) {
                return true;
            }
        }
        return false;
    }

    bool chunks(unsigned int parent, size_t at, size_t end) {
        if (at == end) {
            return true;
        }
        // a damaged file must not try all the combinations
        if (at > end || end - at < kHeader || ++steps_ > 200000) {
            return false;
        }
        const unsigned int id = read16(data, at);
        return canContain(parent, id) && forEachValue(at + 2, 4, [&]() {
                   const size_t size = read32(data, at + 2);
                   return size >= kHeader && size <= end - at && inside(id, at + kHeader, at + size) && chunks(parent, at + size, end);
               });
    }

    bool inside(unsigned int id, size_t at, size_t end) {
        if (id == kObject || id == kFaceMaterial) {
            at = data.find('\0', at);
            if (at == std::string::npos || ++at > end) {
                return false;
            }
        }
        switch (id) {
        case kVertices:
            return count(at, end, 12);
        case kVertexFlags:
        case kFaceMaterial:
            return count(at, end, 2);
        case kTexCoords:
            return count(at, end, 8);
        case kFaces:
            return end - at >= 2 && forEachValue(at, 2, [&]() {
                       return chunks(id, at + 2 + (size_t)read16(data, at) * 8, end);
                   });
        default:
            break;
        }
        const bool parent = id == kEditor || id == kObject || id == kMesh || id == kMaterial || id == kKeyframer || isMap(id) || isTrack(id);
        return !parent || chunks(id, at, end);
    }

    // a count, then its elements up to the end
    bool count(size_t at, size_t end, size_t element) {
        return end - at >= 2 && forEachValue(at, 2, [&]() {
                   return at + 2 + (size_t)read16(data, at) * element == end;
               });
    }

    std::vector<bool> lost_;
    int steps_ = 0;
};

} // namespace

Repair3ds repair3ds(const std::string &path, std::string &data) {
    std::ifstream in(path, std::ios::binary);
    char magic[2] = {};
    if (!in.read(magic, 2) || magic[0] != 'M' || magic[1] != 'M') {
        return Repair3ds::NONE;
    }
    data.assign(magic, 2);
    data.append(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (data.size() < kHeader || read32(data, 2) == data.size()) {
        return Repair3ds::NONE;
    }
    TextModeRepair text;
    if (text.decode(data)) {
        if (!text.solve()) {
            return Repair3ds::FAILED;
        }
        std::fprintf(stderr, "r4: %s: changed by a transfer in text mode, some points can be out of place\n", path.c_str());
        data = std::move(text.data);
    }
    const size_t size = read32(data, 2);
    if (size < kHeader || size > data.size() || !onlyZeros(data, size)) {
        return Repair3ds::NONE;
    }
    data.resize(size);
    return Repair3ds::DONE;
}

} // namespace r4::assets
