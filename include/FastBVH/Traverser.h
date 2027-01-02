#pragma once

#include <FastBVH/BVH.h>

namespace FastBVH {

//! \brief Flags used to configure traverse() method of the BVH.
enum TraverserFlags {
  //! If any intersection exists, return immediately. The Intersection data is not populated.
  OnlyTestOcclusion = 1 << 0,
};

//! \brief Used for traversing a BVH and checking for ray-primitive intersections.
//! \tparam Float The floating point type used by vector components.
//! \tparam Primitive The type of the primitive that the BVH was made with.
//! \tparam Intersector The type of the primitive intersector.
//! \tparam Flags The flags which configure traversal. See @ref TraverserFlags. By default, no flags are active.
template <typename Float, typename Primitive, typename Intersector, TraverserFlags Flags = TraverserFlags(0)>
class Traverser final {
  //! The BVH to be traversed.
  const BVH<Float, Primitive>& bvh;

  /// The ray-primitive intersector.
  Intersector intersector;

 public:
  //! Constructs a new BVH traverser.
  //! \param bvh_ The BVH to be traversed.
  constexpr Traverser(const BVH<Float, Primitive>& bvh_, const Intersector& intersector_) noexcept
      : bvh(bvh_), intersector(intersector_) {}
  //! Traces a single ray throughout the BVH, getting the closest intersection.
  //! \param ray The ray to be traced.
  //! \return An intersection instance.
  //! It may or may not be valid, based on whether or not the ray made a collision.
  Intersection<Float, Primitive> traverse(const Ray<Float>& ray) const;
};

//! \brief Contains implementation details for the @ref Traverser class.
namespace TraverserImpl {

//! \brief Node for storing state information during traversal.
template <typename Float>
struct Traversal final {
  //! The index of the node to be traversed.
  uint32_t i;

  //! Minimum hit time for this node.
  Float mint;

  //! Constructs an uninitialized instance of a traversal context.
  constexpr Traversal() noexcept {}

  //! Constructs an initialized traversal context.
  //! \param i_ The index of the node to be traversed.
  constexpr Traversal(int i_, Float mint_) noexcept : i(i_), mint(mint_) {}
};

template <typename Float>
struct RaySlabCache final {
  const Ray<Float>& ray;

  explicit RaySlabCache(const Ray<Float>& r) noexcept : ray(r) {}

  inline bool intersect(const BBox<Float>& box, Float* tnear, Float* tfar) const noexcept {
    return box.intersect(ray, tnear, tfar);
  }
};

#if defined(__SSE__)
template <>
struct RaySlabCache<float> final {
  __m128 ro;
  __m128 inv_d;

  explicit RaySlabCache(const Ray<float>& r) noexcept
      : ro(BBoxImpl::loadVec3(r.o)), inv_d(BBoxImpl::loadVec3(r.inv_d)) {}

  inline bool intersect(const BBox<float>& box, float* tnear, float* tfar) const noexcept {
    return BBoxImpl::intersectSSE(box, ro, inv_d, tnear, tfar);
  }
};
#endif

}  // namespace TraverserImpl

template <typename Float, typename Primitive, typename Intersector, TraverserFlags Flags>
Intersection<Float, Primitive> Traverser<Float, Primitive, Intersector, Flags>::traverse(const Ray<Float>& ray) const {
  using Traversal = TraverserImpl::Traversal<Float>;

  Intersection<Float, Primitive> intersection;

  // Working set
  // WARNING : The working set size is relatively small here, should be made dynamic or template-configurable
  Traversal todo[64];
  int32_t stackptr = -1;

  const auto nodes = bvh.getNodes();
  const auto build_prims = bvh.getPrimitives();
  const TraverserImpl::RaySlabCache<Float> ray_cache(ray);

  uint32_t ni = 0;

  for (;;) {
    const auto& node = nodes[ni];

    if (node.isLeaf()) {
      for (uint32_t o = 0; o < node.primitive_count; ++o) {
        const auto& obj = build_prims[node.start + o];

        auto current = intersector(obj, ray);
        if (current) {
          // If we're only looking for occlusion, then any hit is good enough to return true
          if (Flags & TraverserFlags::OnlyTestOcclusion) {
            return current;
          }
          if (!(intersection.t < current.t)) {
            intersection = current;
          }
        }
      }
    } else {
      const uint32_t left = ni + 1;
      const uint32_t right = ni + node.right_offset;

      Float tnear0, tfar0, tnear1, tfar1;
      const bool hitc0 = ray_cache.intersect(nodes[left].bbox, &tnear0, &tfar0);
      const bool hitc1 = ray_cache.intersect(nodes[right].bbox, &tnear1, &tfar1);

      if (hitc0 && hitc1) {
        if (tnear1 < tnear0) {
          if (!(tnear0 > intersection.t)) {
            todo[++stackptr] = Traversal(left, tnear0);
          }
          if (!(tnear1 > intersection.t)) {
            ni = right;
            continue;
          }
        } else {
          if (!(tnear1 > intersection.t)) {
            todo[++stackptr] = Traversal(right, tnear1);
          }
          if (!(tnear0 > intersection.t)) {
            ni = left;
            continue;
          }
        }
      } else if (hitc0 && !(tnear0 > intersection.t)) {
        ni = left;
        continue;
      } else if (hitc1 && !(tnear1 > intersection.t)) {
        ni = right;
        continue;
      }
    }

    for (;;) {
      if (stackptr < 0) {
        return intersection;
      }
      const auto next = todo[stackptr--];
      if (!(next.mint > intersection.t)) {
        ni = next.i;
        break;
      }
    }
  }
}

}  // namespace FastBVH
