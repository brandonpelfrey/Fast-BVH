#pragma once

#include <FastBVH/Ray.h>
#include <FastBVH/Vector3.h>

#include <cstdint>
#include <limits>
#include <utility>

#if defined(__SSE__)
#include <xmmintrin.h>
#endif

namespace FastBVH {

//! \brief Represents an axis-aligned bounding box.
//! This could also be called an AABB.
//! It's used to represent the space occupied
//! by a primitive.
//! \tparam Float The floating point type used
//! by the minimum and maximum point components.
template <typename Float>
struct BBox final {
  //! A simple type definition for a 3D vector.
  using Vec3 = Vector3<Float>;

  //! The minimum point of the bounding box.
  Vec3 min;

  //! The maximum point of the bounding box.
  Vec3 max;

  //! The difference between the max and min
  //! points of the bounding box.
  Vec3 extent;

  //! Constructs an uninitialized bounding box.
  constexpr BBox() noexcept {}

  //! Constructs a bounding box with
  //! a specified minimum and maximum.
  constexpr BBox(const Vec3& min, const Vec3& max) noexcept : min(min), max(max), extent(max - min) {}

  //! Constructs a bounding box around
  //! a single point. The volume occupied
  //! by the box after using this construction
  //! will always be zero.
  constexpr BBox(const Vec3& p) noexcept : BBox(p, p) {}

  //! Expands the volume of the bounding box to fit a new point.
  //! \param p The point to expand the volume for.
  void expandToInclude(const Vec3& p) noexcept {
    min = FastBVH::min(min, p);
    max = FastBVH::max(max, p);
    extent = max - min;
  }

  //! Expands the volume of the bounding box to fit the space of another box.
  //! \param b The box to expand the volume for.
  void expandToInclude(const BBox& b) noexcept {
    min = FastBVH::min(min, b.min);
    max = FastBVH::max(max, b.max);
    extent = max - min;
  }

  //! Gets the center of the bounding box.
  //! \return The center of the bounding box.
  Vec3 getCenter() const noexcept { return (max + min) * Float(0.5); }

  //! Checks for intersection between a ray and the box.
  //! \param ray The ray being traced.
  //! \param tnear The scale to the nearest box hit.
  //! \param tfar The scale to the farthest box hit.
  //! \return True if the ray hits the box, false otherwise.
  bool intersect(const Ray<Float>& ray, Float* tnear, Float* tfar) const noexcept;

  //! Determines the index of the dimension
  //! that has the largest space between the
  //! minimum and maximum points of the box.
  //! \return The index of the dimension that
  //! has the most amount of space between the
  //! minimum and maximum box points. A value of
  //! zero indicates the X-axis, a value of one
  //! indicates the Y-axis, and a value of two
  //! indicates the Z-axis.
  uint32_t maxDimension() const noexcept;

  //! Calculates the surface area of the box.
  //! \return The surface area of the bounding box.
  constexpr Float surfaceArea() const noexcept {
    return Float(2) * ((extent.x * extent.z) + (extent.x * extent.y) + (extent.y * extent.z));
  }
};

namespace BBoxImpl {

#if defined(__SSE__)
inline __m128 loadVec3(const Vector3<float>& v) noexcept {
  const __m128 xy = _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64*>(&v.x));
  const __m128 z = _mm_load_ss(&v.z);
  return _mm_movelh_ps(xy, z);
}

inline bool intersectSSE(const BBox<float>& box, __m128 ro, __m128 inv_d, float* tnear, float* tfar) noexcept {
  const __m128 bmin = loadVec3(box.min);
  const __m128 bmax = loadVec3(box.max);

  const __m128 t0 = _mm_mul_ps(_mm_sub_ps(bmin, ro), inv_d);
  const __m128 t1 = _mm_mul_ps(_mm_sub_ps(bmax, ro), inv_d);

  // Use min(t1, t0) and max(t0, t1) so non-NaN signed zeros match upstream swap order,
  // and face-coincident 0 * +-inf NaNs stay in the first operand of max_ss/min_ss.
  const __m128 tmin_v = _mm_min_ps(t1, t0);
  const __m128 tmax_v = _mm_max_ps(t0, t1);

  const __m128 tymin = _mm_shuffle_ps(tmin_v, tmin_v, _MM_SHUFFLE(1, 1, 1, 1));
  const __m128 tzmin = _mm_shuffle_ps(tmin_v, tmin_v, _MM_SHUFFLE(2, 2, 2, 2));
  const __m128 tymax = _mm_shuffle_ps(tmax_v, tmax_v, _MM_SHUFFLE(1, 1, 1, 1));
  const __m128 tzmax = _mm_shuffle_ps(tmax_v, tmax_v, _MM_SHUFFLE(2, 2, 2, 2));

#if !defined(__FINITE_MATH_ONLY__) || !__FINITE_MATH_ONLY__
  const __m128 neg_inf = _mm_set_ss(-std::numeric_limits<float>::infinity());
  const __m128 pos_inf = _mm_set_ss(std::numeric_limits<float>::infinity());
  const float tmin = _mm_cvtss_f32(_mm_max_ss(tzmin, _mm_max_ss(tymin, _mm_max_ss(tmin_v, neg_inf))));
  const float tmax = _mm_cvtss_f32(_mm_min_ss(tzmax, _mm_min_ss(tymax, _mm_min_ss(tmax_v, pos_inf))));
#else
  const float tmin = _mm_cvtss_f32(_mm_max_ss(tzmin, _mm_max_ss(tymin, tmin_v)));
  const float tmax = _mm_cvtss_f32(_mm_min_ss(tzmax, _mm_min_ss(tymax, tmax_v)));
#endif

  if (tmin > tmax) {
    return false;
  }

  *tnear = tmin;
  *tfar = tmax;
  return true;
}
#endif

}  // namespace BBoxImpl

template <typename Float>
inline bool BBox<Float>::intersect(const Ray<Float>& ray, Float* tnear, Float* tfar) const noexcept {
  const Float tx0 = (min.x - ray.o.x) * ray.inv_d.x;
  const Float tx1 = (max.x - ray.o.x) * ray.inv_d.x;
  const Float tmin_x = (tx1 < tx0) ? tx1 : tx0;
  const Float tmax_x = (tx0 > tx1) ? tx0 : tx1;

  const Float ty0 = (min.y - ray.o.y) * ray.inv_d.y;
  const Float ty1 = (max.y - ray.o.y) * ray.inv_d.y;
  const Float tmin_y = (ty1 < ty0) ? ty1 : ty0;
  const Float tmax_y = (ty0 > ty1) ? ty0 : ty1;

  const Float tz0 = (min.z - ray.o.z) * ray.inv_d.z;
  const Float tz1 = (max.z - ray.o.z) * ray.inv_d.z;
  const Float tmin_z = (tz1 < tz0) ? tz1 : tz0;
  const Float tmax_z = (tz0 > tz1) ? tz0 : tz1;

#if !defined(__FINITE_MATH_ONLY__) || !__FINITE_MATH_ONLY__
  Float tmin = -std::numeric_limits<Float>::infinity();
  Float tmax = std::numeric_limits<Float>::infinity();
  tmin = (tmin_x > tmin) ? tmin_x : tmin;
  tmax = (tmax_x < tmax) ? tmax_x : tmax;
  tmin = (tmin_y > tmin) ? tmin_y : tmin;
  tmax = (tmax_y < tmax) ? tmax_y : tmax;
  tmin = (tmin_z > tmin) ? tmin_z : tmin;
  tmax = (tmax_z < tmax) ? tmax_z : tmax;
#else
  const Float tmin_xy = (tmin_y > tmin_x) ? tmin_y : tmin_x;
  const Float tmax_xy = (tmax_y < tmax_x) ? tmax_y : tmax_x;
  const Float tmin = (tmin_z > tmin_xy) ? tmin_z : tmin_xy;
  const Float tmax = (tmax_z < tmax_xy) ? tmax_z : tmax_xy;
#endif

  if (tmin > tmax) {
    return false;
  }

  *tnear = tmin;
  *tfar = tmax;

  return true;
}

#if defined(__SSE__)
template <>
inline bool BBox<float>::intersect(const Ray<float>& ray, float* tnear, float* tfar) const noexcept {
  return BBoxImpl::intersectSSE(*this, BBoxImpl::loadVec3(ray.o), BBoxImpl::loadVec3(ray.inv_d), tnear, tfar);
}
#endif

template <typename Float>
uint32_t BBox<Float>::maxDimension() const noexcept {
  // Assume X axis is longest first
  uint32_t result = 0;

  if (extent[1] > extent[result]) result = 1;

  if (extent[2] > extent[result]) result = 2;

  return result;
}

}  // namespace FastBVH
