// polygon.h - the triangles of a polygon, for the loaders of the formats with polygons of any shape (SuperViewer, Inventor).
#pragma once
#include "r4/math.h"

#include <vector>

namespace r4::assets {

// the triangles of a simple polygon (convex or not), by ears in the plane of its normal, in the winding of the polygon; indices
// in the polygon
std::vector<int> earTriangles(const std::vector<Vec3> &poly, Vec3 normal);

} // namespace r4::assets
