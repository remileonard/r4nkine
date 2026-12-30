// src/assets/repair_3ds.h - the old 3DS files that a transfer changed, made readable again.
#pragma once

#include <string>

namespace r4::assets {

enum class Repair3ds {
    NONE,
    DONE,
    FAILED
};

// Puts the repaired bytes of the file in data. NONE: the file needs no repair (or is not a 3DS file). FAILED: too much is lost.
// - zeros after the main chunk: removed
// - a transfer in text mode, which wrote CR LF for each LF and for each CR: the sizes of the chunks tell which one it was. In
//   the vertices and the faces nothing tells it: these bytes become LF, and some points are a little out of place.
Repair3ds repair3ds(const std::string &path, std::string &data);

} // namespace r4::assets
