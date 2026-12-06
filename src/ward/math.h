#pragma once
// Reflection Ward -- pure maths, no game dependencies, unit-tested by tests/math_tests.cpp.
//
// Lives in src/ward/ (included as "ward/math.h") rather than src/math.h: with src/ on the include
// path, a top-level "math.h" would shadow the C runtime's <math.h> for every file that includes
// <cmath>.
//
// Coordinates are Skyrim world space: +X east, +Y north, +Z up. Units are whatever the caller uses
// consistently (the plugin uses game units; 1 m ~= 70 units).

#include <algorithm>
#include <cmath>

namespace ward
{
	struct Vec3
	{
		float x{ 0.0f };
		float y{ 0.0f };
		float z{ 0.0f };

		constexpr Vec3 operator+(const Vec3& o) const noexcept { return { x + o.x, y + o.y, z + o.z }; }
		constexpr Vec3 operator-(const Vec3& o) const noexcept { return { x - o.x, y - o.y, z - o.z }; }
		constexpr Vec3 operator-() const noexcept { return { -x, -y, -z }; }
		constexpr Vec3 operator*(float s) const noexcept { return { x * s, y * s, z * s }; }
		constexpr Vec3 operator/(float s) const noexcept { return { x / s, y / s, z / s }; }
	};

	[[nodiscard]] constexpr float Dot(const Vec3& a, const Vec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
	[[nodiscard]] inline float    Length(const Vec3& v) noexcept { return std::sqrt(Dot(v, v)); }

	inline constexpr float kEpsilon = 1e-6f;
	inline constexpr float kPi = 3.14159265358979f;

	// Unit vector, or `fallback` when v is (near) zero length.
	[[nodiscard]] inline Vec3 Normalized(const Vec3& v, const Vec3& fallback = { 0.0f, 1.0f, 0.0f }) noexcept
	{
		const float len = Length(v);
		return len > kEpsilon ? v / len : fallback;
	}

	// Mirror reflection of v off a surface with unit normal n:  v' = v - 2 (v.n) n.
	// Speed is preserved; the tangential part is kept and the normal part flips sign.
	[[nodiscard]] constexpr Vec3 Reflect(const Vec3& v, const Vec3& n) noexcept { return v - n * (2.0f * Dot(v, n)); }

	// Skyrim reference angles (radians) -> unit look direction. angle.z is the yaw, clockwise from
	// north (+Y) towards east (+X); angle.x is the pitch, POSITIVE when looking DOWN.
	[[nodiscard]] inline Vec3 DirectionFromAngles(float pitch, float yaw) noexcept
	{
		const float cp = std::cos(pitch);
		return { std::sin(yaw) * cp, std::cos(yaw) * cp, -std::sin(pitch) };
	}

	// The ward: the front cap of a sphere. A point on the sphere belongs to the cap when the angle
	// between (point - center) and `facing` is at most the half-angle; 90 degrees = a hemisphere,
	// the shape of the vanilla ward dome (see README, "Ward shape").
	struct Cap
	{
		Vec3  center;
		Vec3  facing;               // unit
		float radius{ 70.0f };      // game units
		float cosHalfAngle{ 0.0f }; // cos(half-angle); 0 = hemisphere
	};

	[[nodiscard]] inline float CosHalfAngleFromDegrees(float halfAngleDeg) noexcept
	{
		const float d = std::clamp(halfAngleDeg, 1.0f, 180.0f);
		return std::cos(d * kPi / 180.0f);
	}

	struct Hit
	{
		bool  hit{ false };
		float t{ 0.0f };  // fraction of the segment at the hit point
		Vec3  point;      // on the (inflated) sphere surface
		Vec3  normal;     // unit, pointing OUT of the ward
	};

	// Where the segment p0 -> p1 first ENTERS the ward through its curved front surface.
	//  - The sphere is inflated by `extraRadius` (the projectile's own collision radius), so the
	//    projectile's surface, not its centre, touches the ward.
	//  - A segment that starts inside the sphere never hits (it is leaving, or it started inside:
	//    a point-blank shot, or the caster's own projectile).
	//  - Entering through the open back of the cap (from behind the caster) is not a hit.
	[[nodiscard]] inline Hit SegmentEntersCap(const Cap& cap, const Vec3& p0, const Vec3& p1, float extraRadius = 0.0f) noexcept
	{
		const float R = cap.radius + std::max(0.0f, extraRadius);
		const Vec3  d = p1 - p0;
		const Vec3  f = p0 - cap.center;
		const float a = Dot(d, d);
		const float c = Dot(f, f) - R * R;
		if (a < kEpsilon || c <= 0.0f) {
			return {};  // no movement, or starting inside / on the sphere
		}
		const float b = 2.0f * Dot(f, d);
		const float disc = b * b - 4.0f * a * c;
		if (disc < 0.0f) {
			return {};  // the line misses the sphere
		}
		const float t = (-b - std::sqrt(disc)) / (2.0f * a);  // first (entering) root
		if (t < 0.0f || t > 1.0f) {
			return {};  // sphere is behind the start, or beyond this step
		}
		const Vec3 point = p0 + d * t;
		const Vec3 normal = Normalized(point - cap.center, cap.facing);
		if (Dot(normal, Normalized(cap.facing)) < cap.cosHalfAngle) {
			return {};  // entered through the open back / outside the cap
		}
		return { true, t, point, normal };
	}

	struct Bounce
	{
		Vec3 position;  // just outside the ward, along the normal
		Vec3 velocity;  // mirrored, same speed
	};

	// The reflected state for a projectile that hit the ward at `hit` with velocity v: mirrored off
	// the surface, and placed `clearance` units outside the (inflated) sphere along the normal, so
	// its next step starts outside and moves away -- it cannot hit the ward again.
	[[nodiscard]] inline Bounce BounceOff(const Hit& hit, const Vec3& v, float clearance) noexcept
	{
		Vec3 out = Reflect(v, hit.normal);
		// SegmentEntersCap only reports entering hits, so v.n < 0 and out.n > 0. Guard against a
		// grazing (tangential) hit anyway: never leave the ward moving inwards.
		const float vn = Dot(out, hit.normal);
		if (vn < 0.0f) {
			out = out - hit.normal * (2.0f * vn);
		}
		return { hit.point + hit.normal * std::max(0.0f, clearance), out };
	}

	// How far ahead to test this frame: the projectile's step for this frame, stretched by
	// `lookahead` (> 1) to cover frame-time jitter. dt is clamped: a bad or zero delta never turns
	// into a zero-length or a huge probe.
	[[nodiscard]] inline Vec3 PredictedStep(const Vec3& v, float dt, float lookahead) noexcept
	{
		const float safeDt = (dt > 0.0f && dt < 0.25f) ? dt : (1.0f / 30.0f);
		return v * (safeDt * std::max(1.0f, lookahead));
	}
}
