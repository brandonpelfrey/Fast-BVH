#include <FastBVH.h>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "Primitive.h"

namespace {

using namespace FastBVH;

template <typename Float>
struct BoxIntersector final {
  Intersection<Float, Testing::Primitive<Float>> operator()(const Testing::Primitive<Float>& p,
                                                            const Ray<Float>& ray) const noexcept {
    Intersection<Float, Testing::Primitive<Float>> isect;
    Float tnear = 0;
    Float tfar = 0;
    BBox<Float> box(p.min, p.max);
    if (box.intersect(ray, &tnear, &tfar)) {
      isect.t = tnear;
      isect.object = &p;
    }
    return isect;
  }
};

template <typename Float>
struct TestRng {
  uint32_t state = 1337u;
  uint32_t next() noexcept {
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
  }
  Float range(Float lo, Float hi) noexcept {
    return lo + (hi - lo) * static_cast<Float>(next() >> 8) * (Float(1) / Float(16777216));
  }
};

template <typename Float>
bool referenceSlabIntersect(const BBox<Float>& box, const Ray<Float>& ray, Float* tnear, Float* tfar) noexcept {
  Float tmin = (box.min.x - ray.o.x) * ray.inv_d.x;
  Float tmax = (box.max.x - ray.o.x) * ray.inv_d.x;
  if (tmin > tmax) std::swap(tmin, tmax);

  Float tymin = (box.min.y - ray.o.y) * ray.inv_d.y;
  Float tymax = (box.max.y - ray.o.y) * ray.inv_d.y;
  if (tymin > tymax) std::swap(tymin, tymax);

  if ((tmin > tymax) || (tymin > tmax)) return false;

  tmin = std::fmax(tymin, tmin);
  tmax = std::fmin(tymax, tmax);

  Float tzmin = (box.min.z - ray.o.z) * ray.inv_d.z;
  Float tzmax = (box.max.z - ray.o.z) * ray.inv_d.z;
  if (tzmin > tzmax) std::swap(tzmin, tzmax);

  if ((tmin > tzmax) || (tzmin > tmax)) return false;

  tmin = std::fmax(tzmin, tmin);
  tmax = std::fmin(tzmax, tmax);

  *tnear = tmin;
  *tfar = tmax;
  return true;
}

template <typename Float>
void verifyBBoxSlabCases() {
  const BBox<Float> unit({0, 0, 0}, {1, 1, 1});

  // Positive direction hit, negative direction hit, enclosed origin, box behind origin, misses
  struct Case {
    Vector3<Float> o;
    Vector3<Float> d;
    bool hit;
    Float expected_near;
    Float expected_far;
  };
  const std::vector<Case> cases = {
      {{-2, Float(0.5), Float(0.5)}, {1, Float(0.01), Float(-0.01)}, true, 2, 3},
      {{3, Float(0.5), Float(0.5)}, {-1, Float(-0.01), Float(0.01)}, true, 2, 3},
      {{Float(0.5), Float(0.5), Float(0.5)}, {1, Float(0.25), Float(-0.25)}, true, Float(-0.5), Float(0.5)},
      {{5, Float(0.5), Float(0.5)}, {1, Float(0.01), Float(0.01)}, true, -5, -4},
      {{-2, 5, Float(0.5)}, {1, Float(0.01), Float(0.01)}, false, 0, 0},
      {{-2, Float(0.5), 5}, {1, Float(0.01), Float(0.01)}, false, 0, 0},
      // Grazing corner hit where tmin == tmax == 1 (distinguishes > from >=)
      {{-1, 2, Float(0.5)}, {1, -1, Float(0.1)}, true, 1, 1},
  };

  for (const auto& c : cases) {
    Ray<Float> ray(c.o, c.d);
    Float tn = -999;
    Float tf = -999;
    Float ref_tn = -999;
    Float ref_tf = -999;
    const bool got = unit.intersect(ray, &tn, &tf);
    const bool ref = referenceSlabIntersect(unit, ray, &ref_tn, &ref_tf);
    EXPECT_EQ(got, c.hit);
    EXPECT_EQ(got, ref);
    if (got) {
      EXPECT_EQ(tn, ref_tn);
      EXPECT_EQ(tf, ref_tf);
      EXPECT_NEAR(static_cast<double>(tn), static_cast<double>(c.expected_near), 0.1);
      EXPECT_NEAR(static_cast<double>(tf), static_cast<double>(c.expected_far), 0.1);
    }
  }

  // Randomized varied ray-box pairs matching reference slab algorithm
  TestRng<Float> rng;
  for (int i = 0; i < 512; ++i) {
    Vector3<Float> bmin{rng.range(-5, 5), rng.range(-5, 5), rng.range(-5, 5)};
    Vector3<Float> ext{rng.range(Float(0.1), Float(2.0)), rng.range(Float(0.1), Float(2.0)),
                       rng.range(Float(0.1), Float(2.0))};
    BBox<Float> box(bmin, bmin + ext);
    Vector3<Float> o{rng.range(-8, 8), rng.range(-8, 8), rng.range(-8, 8)};
    Vector3<Float> d{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
    if (std::fabs(d.x) < Float(1e-3)) d.x = Float(0.25);
    if (std::fabs(d.y) < Float(1e-3)) d.y = Float(-0.25);
    if (std::fabs(d.z) < Float(1e-3)) d.z = Float(0.25);
    Ray<Float> ray(o, d);

    Float tn = 0, tf = 0, rtn = 0, rtf = 0;
    const bool got = box.intersect(ray, &tn, &tf);
    const bool ref = referenceSlabIntersect(box, ray, &rtn, &rtf);
    ASSERT_EQ(got, ref);
    if (got) {
      EXPECT_EQ(tn, rtn);
      EXPECT_EQ(tf, rtf);
    }
  }
}

#if !defined(__FINITE_MATH_ONLY__) || !__FINITE_MATH_ONLY__
template <typename Float>
void verifyAxisAlignedSlabFaces() {
  const BBox<Float> box({0, 0, 0}, {1, 1, 1});
  const BBox<Float> flat_x({0, 0, 0}, {0, 1, 1});
  const Float p0 = Float(0.0);
  const Float m0 = -Float(0.0);

  struct Case {
    BBox<Float> b;
    Vector3<Float> o;
    Vector3<Float> d;
  };
  const std::vector<Case> cases = {
      {box, {0, Float(0.5), -1}, {p0, p0, 1}}, {box, {1, Float(0.5), -1}, {p0, p0, 1}},
      {box, {Float(0.5), 0, -1}, {p0, p0, 1}}, {box, {Float(0.5), 1, -1}, {p0, p0, 1}},
      {box, {-1, Float(0.5), 0}, {1, p0, p0}}, {box, {-1, Float(0.5), 1}, {1, p0, p0}},
      {box, {0, 0, -1}, {p0, p0, 1}},          {flat_x, {0, Float(0.5), -1}, {p0, p0, 1}},
      {box, {0, Float(0.5), -1}, {m0, p0, 1}}, {box, {1, Float(0.5), -1}, {m0, p0, 1}},
      {box, {-1, 0, -1}, {p0, p0, 1}},         {box, {2, 1, -1}, {p0, p0, 1}},
  };

  for (const auto& c : cases) {
    Ray<Float> ray(c.o, c.d);
    Float tn = -999, tf = -999, rtn = -999, rtf = -999;
    const bool got = c.b.intersect(ray, &tn, &tf);
    const bool ref = referenceSlabIntersect(c.b, ray, &rtn, &rtf);
    EXPECT_EQ(got, ref);
    if (got) {
      EXPECT_FALSE(std::isnan(tn));
      EXPECT_FALSE(std::isnan(tf));
      EXPECT_EQ(tn, rtn);
      EXPECT_EQ(tf, rtf);
    }
  }
}
#endif

template <typename Float>
void verifyTraverserMatchesBruteForce() {
  TestRng<Float> rng;
  std::vector<Testing::Primitive<Float>> primitives;
  primitives.reserve(128);
  for (int i = 0; i < 128; ++i) {
    Vector3<Float> bmin{rng.range(-4, 4), rng.range(-4, 4), rng.range(-4, 4)};
    Vector3<Float> ext{rng.range(Float(0.2), Float(0.8)), rng.range(Float(0.2), Float(0.8)),
                       rng.range(Float(0.2), Float(0.8))};
    primitives.push_back({bmin, bmin + ext});
  }

  Testing::BoxConverter<Float> converter;
  BuildStrategy<Float, 1> builder;
  auto bvh = builder(primitives, converter);

  BoxIntersector<Float> intersector;
  Traverser<Float, Testing::Primitive<Float>, BoxIntersector<Float>> traverser(bvh, intersector);
  Traverser<Float, Testing::Primitive<Float>, BoxIntersector<Float>, TraverserFlags::OnlyTestOcclusion> occ_traverser(
      bvh, intersector);

  std::size_t hits = 0;
  std::size_t misses = 0;
  for (int i = 0; i < 256; ++i) {
    Vector3<Float> o{rng.range(-8, 8), rng.range(-8, 8), rng.range(-8, 8)};
    Vector3<Float> d{rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1)};
    if (std::fabs(d.x) < Float(1e-3)) d.x = Float(0.3);
    if (std::fabs(d.y) < Float(1e-3)) d.y = Float(-0.3);
    if (std::fabs(d.z) < Float(1e-3)) d.z = Float(0.3);
    Ray<Float> ray(o, normalize(d));

    const auto got = traverser.traverse(ray);
    const auto occ = occ_traverser.traverse(ray);

    Intersection<Float, Testing::Primitive<Float>> brute;
    for (const auto& p : primitives) {
      auto cur = intersector(p, ray);
      if (cur) {
        brute = closest(brute, cur);
      }
    }

    const bool got_hit = (got.object != nullptr);
    const bool brute_hit = (brute.object != nullptr);
    EXPECT_EQ(got_hit, brute_hit);
#if !defined(__FINITE_MATH_ONLY__) || !__FINITE_MATH_ONLY__
    EXPECT_EQ(static_cast<bool>(got), brute_hit);
    EXPECT_EQ(static_cast<bool>(occ), brute_hit);
#else
    (void)occ;
#endif
    if (brute_hit) {
      ++hits;
      EXPECT_EQ(got.t, brute.t);
      EXPECT_EQ(got.object, brute.object);
    } else {
      ++misses;
    }
  }
  EXPECT_GT(hits, 0u);
  EXPECT_GT(misses, 0u);
}

}  // namespace

TEST(BBoxAndTraverserTest, slabIntersectionMatchesReference) {
  verifyBBoxSlabCases<float>();
  verifyBBoxSlabCases<double>();
  verifyBBoxSlabCases<long double>();
}

#if !defined(__FINITE_MATH_ONLY__) || !__FINITE_MATH_ONLY__
TEST(BBoxAndTraverserTest, axisAlignedSlabFacesMatchReference) {
  verifyAxisAlignedSlabFaces<float>();
  verifyAxisAlignedSlabFaces<double>();
  verifyAxisAlignedSlabFaces<long double>();
}
#endif

TEST(BBoxAndTraverserTest, traverserMatchesBruteForceAndOcclusion) {
  verifyTraverserMatchesBruteForce<float>();
  verifyTraverserMatchesBruteForce<double>();
  verifyTraverserMatchesBruteForce<long double>();
}
