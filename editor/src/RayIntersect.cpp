// =============================================================================
// Ray intersection and BVH traversal
// =============================================================================
// Split out of BVH.cpp for the same reason Shading.cpp was split out of
// RayTracer.cpp: the unit the linker can swap is a whole translation unit, so
// the student's work has to live in a file of its own. See SOLUTION-LIBRARIES.md
// and ASSIGNMENTS.md.
//
// BVH.cpp keeps everything that stays given -- the AABB bookkeeping, build()'s
// setup, and fillTriangleHit(), which populates a Hit once a triangle has been
// intersected. This file holds the six functions that ARE the assignment:
//
//   AABB::intersect       the slab test
//   intersectTriangle     Moller-Trumbore
//   BVH::buildRecursive   median split on the widest centroid axis
//   BVH::intersect        traversal for the nearest hit
//   BVH::occluded         traversal that stops at the first blocker
//   BVH::transmittance    traversal that accumulates through transparent hits
//
// All six move together on purpose. The three traversals are the same loop with
// three different stopping rules, so leaving any one of them in the repo hands
// over the other two.
//
// A note on why fillTriangleHit is NOT part of this: deciding which normal to
// use for shading and which for sidedness is a genuinely subtle piece of
// Whitted-tracer lore that took a bug hunt to get right, and it belongs to the
// shading assignment's territory rather than to "walk a tree and intersect a
// triangle". Students calling it get a correct Hit the moment their traversal
// finds the right triangle, which keeps the failure they are debugging squarely
// inside their own code.

#include "BVH.h"

// transmittance() asks each hit shape for its transparency, so the full
// definition is needed here - BVH.h only forward-declares Shape.
#include "Shape.h"

#include <algorithm>
#include <limits>
#include <cmath>

// ---------------------------------------------------------------- AABB ----

bool AABB::intersect(const Ray& r, const glm::vec3& invDir, float tMin, float tMax) const {
    // TODO: (bvh): the slab test -- does this ray cross this box
    // For each of the three axes, find where the ray crosses the two planes
    // of that slab, keep the running [tMin, tMax] overlap, and reject as soon
    // as the interval closes. invDir is 1/direction, precomputed by the
    // caller so this stays division-free.
    //
    // Watch the degenerate case: a flat box (a floor, any planar mesh) has
    // zero extent on one axis, so tMin == tMax exactly on that slab.

    // ray_t: inital intersection time interval, will be iteratively shrunk
    
    const glm::vec3& ray_orig  = r.origin;     // Anchor (Q)
    //const glm::vec3& ray_dir   = r.direction;  // Direction (d)

    // Axis Loop
    for (int axis = 0; axis < 3; axis++) {

        const float adinv = invDir[axis];                // Precomputed 1.0f / direction
        float t0 = (mn[axis] - ray_orig[axis]) * adinv; // Calculate start time of intersection
        float t1 = (mx[axis] - ray_orig[axis]) * adinv; // Calculate end time of intersection

        //const interval& ax    = axis_interval(axis); // Bounding interval along current axis
        //const double    adinv = 1.0 / ray_dir[axis]; // Equation denominator 
        //auto t0 = (ax.min - ray_orig[axis]) * adinv; // Calculate start time of intersection
        //auto t1 = (ax.max - ray_orig[axis]) * adinv; // Calculate end time of intersection
        
        if (t0 < t1) {
            // Ray goes along the axis
            if (t0 > tMin) tMin = t0; // Shrink time lower bound
            if (t1 < tMax) tMax = t1; // Shrink time upper bound
        } else {
            // Ray goes against the axis
            if (t1 > tMin) tMin  = t1; // Shrink time lower bound
            if (t0 < tMax) tMax  = t0; // Shrink time upper bound
        }

        if (tMax <= tMin) return false; // Check if time interval is empty
    }
    return true; // Time interval not empty = hit
}

// ------------------------------------------------------------ triangle ----

bool intersectTriangle(const RayTriangle& tri, const Ray& ray,
                       float tMin, float tMax,
                       float& tOut, float& uOut, float& vOut) {
    // TODO: (bvh): Moller-Trumbore ray/triangle intersection
    // Moller-Trumbore. Return false unless the ray meets the triangle's
    // plane within [tMin, tMax] AND lands inside the triangle; on a hit write
    // the distance to tOut and the barycentric coordinates to uOut and vOut.
    //
    // Those barycentrics are not bookkeeping -- fillTriangleHit uses them to
    // interpolate the shading normal and the texture coordinate, so a hit
    // reported with wrong u,v renders as flat shading and smeared textures
    // rather than as a missing triangle.
    //
    // Do NOT cull backfaces: refraction has to hit the far side of a closed
    // mesh from the inside, so a negative determinant is a legitimate hit.

    constexpr float EPSILON = 1e-7f;

    glm::vec3 edge1 = tri.v1 - tri.v0;
    glm::vec3 edge2 = tri.v2 - tri.v0;

    glm::vec3 pvec = glm::cross(ray.direction, edge2);
    float det = glm::dot(edge1, pvec);

    // Ray is parallel to the triangle (two-sided check)
    if (std::abs(det) < EPSILON) return false;

    float invDet = 1.0f / det;

    glm::vec3 tvec = ray.origin - tri.v0;
    float u = glm::dot(tvec, pvec) * invDet;
    if (u < 0.0f || u > 1.0f) return false;

    glm::vec3 qvec = glm::cross(tvec, edge1);
    float v = glm::dot(ray.direction, qvec) * invDet;
    if (v < 0.0f || u + v > 1.0f) return false;

    float t = glm::dot(edge2, qvec) * invDet;
    if (t < tMin || t > tMax) return false;

    // Only write to output references once a valid hit is confirmed
    tOut = t;
    uOut = u;
    vOut = v;
    return true;

}

// ----------------------------------------------------------------- BVH ----

//******************************************************************************************************************
// Bounding Box Comparator Functions

static bool box_compare(const std::vector<RayTriangle>& tris, int a, int b, int axis_index) {
    // Compare triangle centroids along axis_index
    float a_centroid = (tris[a].v0[axis_index] + tris[a].v1[axis_index] + tris[a].v2[axis_index]) / 3.0f;
    float b_centroid = (tris[b].v0[axis_index] + tris[b].v1[axis_index] + tris[b].v2[axis_index]) / 3.0f;
    return a_centroid < b_centroid;
}

static bool box_x_compare(const std::vector<RayTriangle>& tris, int a, int b) {
    return box_compare(tris, a, b, 0); 
}
static bool box_y_compare(const std::vector<RayTriangle>& tris, int a, int b) {
    return box_compare(tris, a, b, 1); 
}
static bool box_z_compare(const std::vector<RayTriangle>& tris, int a, int b) {
    return box_compare(tris, a, b, 2); 
}
//________________________________________________________________________________________________________________________

int BVH::buildRecursive(const std::vector<RayTriangle>& tris, int start, int count, int depth) {
    // TODO: (bvh): build one node -- bound it, decide leaf or split, recurse
    // Build the subtree covering indices[start .. start+count) and return the
    // index of the node you created.
    //
    // Push a Node FIRST and remember its index: the recursive calls push
    // their own nodes, so `nodes` reallocates underneath you. Holding a
    // Node& across a recursive call is the classic way to break this.
    //
    // Bound the range, then either stop (a leaf records start and count) or
    // partition it and recurse. std::nth_element on `indices`, keyed on the
    // triangle centroid along the widest axis of the CENTROID bounds, gives
    // a median split in O(n) without sorting.
    //
    // Two stopping rules you need beyond "few enough triangles": a depth cap,
    // and coincident centroids -- an unsplittable set recurses forever
    // because every split puts all the triangles back on one side.
    //
    // Interior nodes must set count = 0; traversal uses count > 0 to mean
    // "leaf".
    //
    // Returning one big leaf (start, count, no recursion) is a legal BVH and
    // renders correctly -- just at brute-force speed. Start there, confirm
    // the image is right, then make it a tree.

    // Push a Node FIRST and remember its index
    int nodeIdx = static_cast<int>(nodes.size());
    nodes.emplace_back();

    int end = start + count;

    // Build new bounding box upfront
    AABB bbox;
    for (int object_index = start; object_index < end; object_index++) {
        const RayTriangle& tri = tris[indices[object_index]];
        bbox.expand(tri.v0);
        bbox.expand(tri.v1);
        bbox.expand(tri.v2);
    }
    nodes[nodeIdx].box = bbox;

    // Choose longest axis
    glm::vec3 extent = bbox.mx - bbox.mn;
    int axis = (extent.x > extent.y && extent.x > extent.z) ? 0
             : (extent.y > extent.z)                        ? 1
                                                            : 2;

    auto comparator = [&](int a, int b) {
        return (axis == 0) ? box_x_compare(tris, a, b)
             : (axis == 1) ? box_y_compare(tris, a, b)
                           : box_z_compare(tris, a, b);
    };

    // Quantity of input elements 
    int object_span = count;
    
    // Leaf node condition (2 or fewer elements, or max depth reached)
    if (object_span <= 2 || depth >= 64) {
        nodes[nodeIdx].start = start;
        nodes[nodeIdx].count = count; // Leaf nodes use count > 0
        // End recursion

    // More than 2 elements
    } else {
        std::sort(indices.begin() + start, indices.begin() + end, comparator);
        int mid_count = object_span / 2; // Cut input in half, divide into two subtrees

        int leftIdx  = buildRecursive(tris, start, mid_count, depth + 1);                 // Recursive call
        int rightIdx = buildRecursive(tris, start + mid_count, count - mid_count, depth + 1); // Recursive call

        nodes[nodeIdx].left  = leftIdx;
        nodes[nodeIdx].right = rightIdx;
        nodes[nodeIdx].count = 0; // Interior nodes must set count = 0
    }

    return nodeIdx;
}



bool BVH::intersect(const std::vector<RayTriangle>& tris,
                    const Ray& ray, float tMin, float tMax, Hit& out) const {
    // TODO: (bvh): traverse for the NEAREST hit
    // Walk the tree from the root and leave `out` describing the CLOSEST
    // triangle hit in [tMin, tMax]; return whether there was one.
    //
    // An explicit stack of node indices rather than recursion: this runs once
    // per pixel per bounce, and the call overhead shows up in the frame time.
    //
    // Test a node's box before opening it, and test it against the nearest
    // hit SO FAR, not against tMax -- that shrinking interval is most of what
    // the tree buys you. count > 0 means a leaf: intersect its triangles.
    // Otherwise push the children.
    //
    // On a hit that beats the current nearest, call fillTriangleHit(); it is
    // given, and handles the normal and texture-coordinate interpolation.
    //
    // Precompute invDir = 1/direction once per ray -- AABB::intersect expects
    // it, and recomputing per node puts three divisions in the hot loop.

    if (nodes.empty()) return false;

    glm::vec3 invDir = 1.0f / ray.direction; // Precompute inverse direction once
    bool hitAnything = false;
    float closestSoFar = tMax; // Shrinks as we find closer triangles

    // Explicit stack of node indices (replaces recursion)
    int stack[64];
    int stackPtr = 0;
    stack[stackPtr++] = 0; // Push root node

    while (stackPtr > 0) {
        const Node& node = nodes[stack[--stackPtr]]; // Pop next node

        // Skip node if ray misses its bounding box
        if (!node.box.intersect(ray, invDir, tMin, closestSoFar)) continue;

        // Leaf node: test all triangles in this leaf
        if (node.count > 0) {
            for (int i = 0; i < node.count; i++) {
                int triIndex = indices[node.start + i];
                float t, u, v;

                if (intersectTriangle(tris[triIndex], ray, tMin, closestSoFar, t, u, v)) {
                    hitAnything  = true;
                    closestSoFar = t; // Update upper bound for future checks
                    fillTriangleHit(tris[triIndex], triIndex, ray, t, u, v, out);
                }
            }
        // Interior node: push children onto stack
        } else {
            if (node.left  != -1) stack[stackPtr++] = node.left;
            if (node.right != -1) stack[stackPtr++] = node.right;
        }
    }

    return hitAnything;
}

bool BVH::occluded(const std::vector<RayTriangle>& tris,
                   const Ray& ray, float tMin, float tMax,
                   const Shape* ignore) const {
    // TODO: (bvh): traverse for ANY hit -- shadow rays
    // Same walk as intersect(), one stopping rule different: a shadow ray only
    // asks "is anything in the way", so return true at the FIRST hit and stop
    // walking. Nothing shrinks here -- there is no nearest hit to track.
    //
    // `ignore` is the shape the ray started from; skip its triangles. Without
    // that, a surface shadows itself and everything goes black.

    if (nodes.empty()) return false;

    glm::vec3 invDir = 1.0f / ray.direction; // Precompute inverse direction once

    // Explicit stack of node indices
    int stack[64];
    int stackPtr = 0;
    stack[stackPtr++] = 0; // Push root node

    while (stackPtr > 0) {
        const Node& node = nodes[stack[--stackPtr]]; // Pop next node

        // Skip node if ray misses its bounding box
        if (!node.box.intersect(ray, invDir, tMin, tMax)) continue;

        // Leaf node: stop at the very first blocking hit
        if (node.count > 0) {
            for (int i = 0; i < node.count; i++) {
                int triIndex = indices[node.start + i];
                const RayTriangle& tri = tris[triIndex];

                if (tri.shape == ignore) continue; // Prevent self-shadowing

                float t, u, v;
                if (intersectTriangle(tri, ray, tMin, tMax, t, u, v)) {
                    return true; // Any hit blocks the shadow ray
                }
            }
        // Interior node: push children onto stack
        } else {
            if (node.left  != -1) stack[stackPtr++] = node.left;
            if (node.right != -1) stack[stackPtr++] = node.right;
        }
    }

    return false;
}

float BVH::transmittance(const std::vector<RayTriangle>& tris,
                         const Ray& ray, float tMin, float tMax,
                         const Shape* ignore) const {
    // TODO: (bvh): traverse accumulating through transparent surfaces
    // The third stopping rule. occluded() cannot answer this question: it
    // stops at the first triangle, which makes a sheet of glass shadow exactly
    // like a brick.
    //
    // Walk the whole ray, and for every triangle actually hit multiply a
    // running factor by that shape's getTransparency(). Return 1 for a clear
    // line of sight, 0 once anything opaque is in the way.
    //
    // Each surface crossed takes its cut, so a solid block contributes twice
    // -- once entering, once leaving. That is wanted, not a bug: a thick
    // object should shadow more than a pane of glass.
    //
    // Two early exits keep this affordable: an opaque hit ends it outright,
    // and so does a factor small enough to be indistinguishable from black.
    //
    // Returning 1.0f is the no-shadow checkpoint; returning
    // occluded(...) ? 0.0f : 1.0f gives you hard shadows to build on.

      if (nodes.empty()) return 1.0f;

    glm::vec3 invDir = 1.0f / ray.direction; // Precompute inverse direction once
    float factor = 1.0f;                     // Running light survival factor

    // Explicit stack of node indices
    int stack[64];
    int stackPtr = 0;
    stack[stackPtr++] = 0; // Push root node

    while (stackPtr > 0) {
        const Node& node = nodes[stack[--stackPtr]]; // Pop next node

        // Skip node if ray misses its bounding box
        if (!node.box.intersect(ray, invDir, tMin, tMax)) continue;

        // Leaf node: accumulate transparency across all triangles hit
        if (node.count > 0) {
            for (int i = 0; i < node.count; i++) {
                int triIndex = indices[node.start + i];
                const RayTriangle& tri = tris[triIndex];

                if (tri.shape == ignore) continue; // Prevent self-shadowing

                float t, u, v;
                if (intersectTriangle(tri, ray, tMin, tMax, t, u, v)) {
                    float transparency = tri.shape->getTransparency();
                    if (transparency <= 0.0f) return 0.0f; // Opaque hit blocks all light

                    factor *= transparency;
                    if (factor < 0.001f) return 0.0f; // Too dark to matter, exit early
                }
            }
        // Interior node: push children onto stack
        } else {
            if (node.left  != -1) stack[stackPtr++] = node.left;
            if (node.right != -1) stack[stackPtr++] = node.right;
        }
    }

    return factor;
}
