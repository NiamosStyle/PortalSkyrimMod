#pragma once
// Portal Spheres -- pure math, no game dependencies, unit-tested by tests/math_tests.cpp.
//
// Lives in src/portal/ (included as "portal/math.h") rather than src/math.h: with src/ on the
// include path, a top-level "math.h" would shadow the C runtime's <math.h> for every file that
// includes <cmath>.
//
// Coordinates are Skyrim world space: +X east, +Y north, +Z up. Units are whatever the caller
// uses consistently (the plugin uses game units; 1 m ~= 70 units).

#include <algorithm>
#include <cmath>

namespace portal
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
	[[nodiscard]] constexpr Vec3  Cross(const Vec3& a, const Vec3& b) noexcept
	{
		return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
	}
	[[nodiscard]] inline float Length(const Vec3& v) noexcept { return std::sqrt(Dot(v, v)); }

	inline constexpr float kEpsilon = 1e-6f;

	// Unit vector, or `fallback` when v is (near) zero length.
	[[nodiscard]] inline Vec3 Normalized(const Vec3& v, const Vec3& fallback = { 0.0f, 1.0f, 0.0f }) noexcept
	{
		const float len = Length(v);
		return len > kEpsilon ? v / len : fallback;
	}

	// Orthonormal right-handed frame whose `forward` is the given direction.
	struct Basis
	{
		Vec3 right;
		Vec3 up;
		Vec3 forward;
	};

	// Facing basis: forward = normalized dir; up is as close to world +Z as possible. When the
	// direction is (near) vertical -- a sphere on a floor or ceiling -- world +Y (north) is used
	// as the reference instead, so the frame is still well defined and deterministic.
	[[nodiscard]] inline Basis FacingBasis(const Vec3& dir) noexcept
	{
		const Vec3 f = Normalized(dir);
		const Vec3 worldUp{ 0.0f, 0.0f, 1.0f };
		const Vec3 ref = std::abs(Dot(f, worldUp)) > 0.999f ? Vec3{ 0.0f, 1.0f, 0.0f } : worldUp;
		const Vec3 r = Normalized(Cross(f, ref), { 1.0f, 0.0f, 0.0f });
		const Vec3 u = Cross(r, f);
		return { r, u, f };
	}

	// Row-major 3x3 matrix (rows r0..r2): (M * v).x = Dot(r0, v), etc.
	struct Mat3
	{
		Vec3 r0, r1, r2;

		[[nodiscard]] constexpr Vec3 operator*(const Vec3& v) const noexcept { return { Dot(r0, v), Dot(r1, v), Dot(r2, v) }; }
	};

	[[nodiscard]] constexpr float Determinant(const Mat3& m) noexcept { return Dot(m.r0, Cross(m.r1, m.r2)); }

	// Rotation that carries `from`'s axes onto `to`'s axes (right->right, up->up, fwd->fwd):
	// R = M_to * M_from^T, where M_x has the basis vectors as COLUMNS.
	[[nodiscard]] constexpr Mat3 BasisToBasis(const Basis& from, const Basis& to) noexcept
	{
		// Row i of R is sum_k to.k[i] * from.k   (k over right, up, forward)
		auto row = [&](float tr, float tu, float tf) {
			return from.right * tr + from.up * tu + from.forward * tf;
		};
		return {
			row(to.right.x, to.up.x, to.forward.x),
			row(to.right.y, to.up.y, to.forward.y),
			row(to.right.z, to.up.z, to.forward.z),
		};
	}

	// The portal rotation. Entering sphere A means travelling INTO it (against A's facing), so
	// A's entry frame is FacingBasis(-facingA); leaving B means travelling OUT along B's facing,
	// so B's exit frame is FacingBasis(facingB). A velocity expressed in A's entry frame is
	// re-expressed in B's exit frame. Pure rotation: speed is preserved exactly.
	[[nodiscard]] inline Mat3 PortalRotation(const Vec3& facingA, const Vec3& facingB) noexcept
	{
		return BasisToBasis(FacingBasis(-facingA), FacingBasis(facingB));
	}

	[[nodiscard]] inline Vec3 TransformVelocity(const Vec3& v, const Vec3& facingA, const Vec3& facingB) noexcept
	{
		return PortalRotation(facingA, facingB) * v;
	}

	// ---- Floor and ceiling spheres ----------------------------------------------------------
	// PortalRotation takes a floor sphere's sideways axes from the floor's slight tilt, so between
	// two nearly flat floors the turn is arbitrary (in game: a bandit thrown into a floor sphere
	// came out of the other one turned ~90 degrees). The compass rule replaces it for floor/ceiling
	// pairs: horizontal travel direction is kept; only the vertical part is mapped.

	inline constexpr float kFloorLikeZ = 0.7f;  // |facing.z| above this (slopes under ~45 deg) is a floor or ceiling

	[[nodiscard]] inline bool FloorLike(const Vec3& facing) noexcept { return std::abs(Normalized(facing).z) > kFloorLikeZ; }

	// Half turn (180 degrees) about unit axis a: R = 2 a a^T - I.
	[[nodiscard]] constexpr Mat3 HalfTurn(const Vec3& a) noexcept
	{
		return {
			{ 2 * a.x * a.x - 1, 2 * a.x * a.y, 2 * a.x * a.z },
			{ 2 * a.y * a.x, 2 * a.y * a.y - 1, 2 * a.y * a.z },
			{ 2 * a.z * a.x, 2 * a.z * a.y, 2 * a.z * a.z - 1 },
		};
	}

	[[nodiscard]] inline bool CompassPair(const Vec3& facingA, const Vec3& facingB) noexcept { return FloorLike(facingA) && FloorLike(facingB); }

	// The rotation applied to a transit A -> B. With `compass` and both spheres floor/ceiling-like:
	//  * floor -> ceiling (or ceiling -> floor): identity. Falling into a floor, you fall out of the
	//    ceiling, still heading the same way.
	//  * floor -> floor (or ceiling -> ceiling): half turn about the horizontal travel direction, so
	//    down becomes up and the compass heading is kept. A proper rotation, so it can also turn a
	//    ragdoll's bodies. No horizontal motion -> axis north (any horizontal axis works).
	// Otherwise PortalRotation.
	[[nodiscard]] inline Mat3 ExitRotation(const Vec3& facingA, const Vec3& facingB, const Vec3& travel, bool compass) noexcept
	{
		if (!compass) {
			return PortalRotation(facingA, facingB);
		}
		if (!CompassPair(facingA, facingB)) {
			// Floor <-> wall: treat the floor as perfectly flat and give it a fixed compass frame (its
			// "up" is north) instead of one taken from its tilt. A straight drop into a floor sphere then
			// leaves a wall sphere exactly horizontally (in game a 12-degree floor tilt sent a straight
			// drop out of a wall 11 degrees downward).
			const auto stable = [](const Vec3& dir) {
				if (!FloorLike(dir)) {
					return FacingBasis(dir);
				}
				const Vec3 f{ 0.0f, 0.0f, dir.z > 0.0f ? 1.0f : -1.0f };
				const Vec3 r = Normalized(Cross(f, { 0.0f, 1.0f, 0.0f }), { 1.0f, 0.0f, 0.0f });
				return Basis{ r, Cross(r, f), f };
			};
			return BasisToBasis(stable(-facingA), stable(facingB));
		}
		if ((facingA.z > 0.0f) != (facingB.z > 0.0f)) {
			return { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
		}
		return HalfTurn(Normalized(Vec3{ travel.x, travel.y, 0.0f }, { 0.0f, 1.0f, 0.0f }));
	}

	// Same direction, magnitude at most maxSpeed (maxSpeed <= 0 means "stop").
	[[nodiscard]] inline Vec3 ClampSpeed(const Vec3& v, float maxSpeed) noexcept
	{
		if (maxSpeed <= 0.0f) {
			return {};
		}
		const float len = Length(v);
		return len > maxSpeed ? v * (maxSpeed / len) : v;
	}

	// Exit velocity for a transit A -> B, with the optional behaviours from the settings menu.
	//   straightOut:    ignore the entry direction; leave along B's facing at the entry speed.
	//   minOutward > 0: after the rotation, guarantee at least this much speed out of B (adds
	//                   along B's facing only, so sideways motion is kept).
	// Result is clamped to maxSpeed. With both options off this is TransformVelocity + ClampSpeed.
	// R is the transit rotation (ExitRotation / PortalRotation).
	[[nodiscard]] inline Vec3 ExitVelocity(const Vec3& vIn, const Mat3& R, const Vec3& facingB, bool straightOut, float minOutward, float maxSpeed) noexcept
	{
		const Vec3 out = Normalized(facingB, { 0.0f, 0.0f, 1.0f });
		Vec3       v = straightOut ? out * Length(vIn) : R * vIn;
		if (minOutward > 0.0f) {
			const float along = Dot(v, out);
			if (along < minOutward) {
				v = v + out * (minOutward - along);
			}
		}
		return ClampSpeed(v, maxSpeed);
	}

	[[nodiscard]] inline Vec3 ExitVelocity(const Vec3& vIn, const Vec3& facingA, const Vec3& facingB, bool straightOut, float minOutward,
		float maxSpeed) noexcept
	{
		return ExitVelocity(vIn, PortalRotation(facingA, facingB), facingB, straightOut, minOutward, maxSpeed);
	}

	// Points along an upright actor's body that are tested for entering a sphere, as vertical offsets
	// from the body's centre. One point (the centre) for anything up to human size; taller actors add a
	// point near the feet and one near the head, so a floor sphere catches a giant or a mammoth walking
	// over it (in game their centre, ~2.5 m up, passed above a floor sphere every time).
	inline constexpr float kTallActorHeight = 160.0f;  // units; a human is ~128
	inline constexpr float kBodyEndInset = 40.0f;      // units in from the feet / top of the head

	[[nodiscard]] inline int BodySampleOffsets(float height, float (&out)[3]) noexcept
	{
		out[0] = 0.0f;
		if (!(height > kTallActorHeight)) {
			return 1;
		}
		const float half = height * 0.5f - kBodyEndInset;
		out[1] = -half;
		out[2] = half;
		return 3;
	}

	// True when the segment p0->p1 ENTERS the sphere (center c, radius r): p0 starts outside and
	// some point of the segment lies inside or on the sphere. A segment that starts inside is
	// not an entry (it is already in the sphere, e.g. it was just placed there).
	[[nodiscard]] inline bool SegmentCrossesSphere(const Vec3& p0, const Vec3& p1, const Vec3& c, float r) noexcept
	{
		const float r2 = r * r;
		const Vec3  m = p0 - c;
		if (Dot(m, m) <= r2) {
			return false;  // starts inside
		}
		const Vec3  d = p1 - p0;
		const float dd = Dot(d, d);
		float       t = 0.0f;
		if (dd > kEpsilon) {
			t = std::clamp(-Dot(m, d) / dd, 0.0f, 1.0f);
		}
		const Vec3 closest = m + d * t;
		return Dot(closest, closest) <= r2;
	}

	// Linked portals: A and B are one space seen from two places. A body that goes straight into A leaves
	// the ball on its far side; in B it leaves at the same point of B's ball, with no turn. This is that
	// far point: where the line from `origin` along unit `dir` leaves the sphere (center c, radius r).
	// `origin` may be inside the sphere. False when the line misses it or the exit lies behind `origin`.
	[[nodiscard]] inline bool SphereFarPoint(const Vec3& origin, const Vec3& dir, const Vec3& c, float r, Vec3& out) noexcept
	{
		const Vec3  m = origin - c;
		const float b = Dot(m, dir);
		const float disc = b * b - (Dot(m, m) - r * r);
		if (disc < 0.0f) {
			return false;
		}
		const float t = -b + std::sqrt(disc);
		if (t < 0.0f) {
			return false;
		}
		out = origin + dir * t;
		return true;
	}

	// The screen rectangle a ball covers, as view tangents (sideways / depth, up / depth). `rel` is the ball's
	// centre in camera space: x right, y up, z forward. Each side is widened by `extra` radians (what a lens on
	// the ball looks beyond its outline). A side that reaches past the edge of sight comes back as -/+kTangentAll:
	// the caller clamps to its frustum. False when the camera is inside the ball or the ball is wholly behind or
	// beside the camera. It is the same from every side: a ball has no facing.
	inline constexpr float kTangentAll = 1.0e9f;

	[[nodiscard]] inline bool SphereTangentRect(const Vec3& rel, float radius, float extra, float& left, float& right, float& bottom, float& top) noexcept
	{
		if (Dot(rel, rel) <= radius * radius) {
			return false;
		}
		const float limit = 1.5607963f;  // a hundredth of a radian short of a right angle
		auto        axis = [&](float side, float& lo, float& hi) {
			lo = -kTangentAll;
			hi = kTangentAll;
			const float h = std::sqrt(side * side + rel.z * rel.z);
			if (h <= radius) {
				return true;  // the camera is inside the ball's silhouette along this axis
			}
			const float mid = std::atan2(side, rel.z);
			const float half = std::asin(radius / h) + extra;
			if (mid - half >= limit || mid + half <= -limit) {
				return false;
			}
			if (mid - half > -limit) {
				lo = std::tan(mid - half);
			}
			if (mid + half < limit) {
				hi = std::tan(mid + half);
			}
			return true;
		};
		return axis(rel.x, left, right) && axis(rel.y, bottom, top);
	}

	// Which way a newly placed sphere faces:
	//  * surface hit with a usable normal  -> straight out of the surface (the normal)
	//  * open air, or no usable normal     -> back toward the caster
	//  * caster on top of the sphere too   -> world up (last resort, never NaN)
	[[nodiscard]] inline Vec3 PlacementFacing(bool hitSurface, const Vec3& hitNormal, const Vec3& center, const Vec3& casterPos) noexcept
	{
		if (hitSurface && Length(hitNormal) > 0.5f) {
			return Normalized(hitNormal);
		}
		return Normalized(casterPos - center, { 0.0f, 0.0f, 1.0f });
	}

	// Unit quaternion (x, y, z, w), Havok's layout and convention: q rotates v as q v q*.
	struct Quat
	{
		float x{ 0.0f }, y{ 0.0f }, z{ 0.0f }, w{ 1.0f };
	};

	// a * b: apply b first, then a.
	[[nodiscard]] constexpr Quat Mul(const Quat& a, const Quat& b) noexcept
	{
		return {
			a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
			a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
			a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
			a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
		};
	}

	[[nodiscard]] constexpr Vec3 Rotate(const Quat& q, const Vec3& v) noexcept
	{
		const Vec3 u{ q.x, q.y, q.z };
		const Vec3 t = Cross(u, v) * 2.0f;
		return v + t * q.w + Cross(u, t);
	}

	// Quaternion of a proper rotation matrix (Shepperd's method: pick the largest diagonal term).
	[[nodiscard]] inline Quat QuatFromMat3(const Mat3& m) noexcept
	{
		const float m00 = m.r0.x, m01 = m.r0.y, m02 = m.r0.z;
		const float m10 = m.r1.x, m11 = m.r1.y, m12 = m.r1.z;
		const float m20 = m.r2.x, m21 = m.r2.y, m22 = m.r2.z;
		const float tr = m00 + m11 + m22;
		Quat        q;
		if (tr > 0.0f) {
			const float s = std::sqrt(tr + 1.0f) * 2.0f;
			q = { (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s };
		} else if (m00 > m11 && m00 > m22) {
			const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
			q = { 0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s };
		} else if (m11 > m22) {
			const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
			q = { (m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s };
		} else {
			const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
			q = { (m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s };
		}
		const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
		return { q.x / n, q.y / n, q.z / n, q.w / n };
	}

	// Skyrim reference angles for a direction: yaw (angle.z) is clockwise from north (+Y),
	// pitch (angle.x) is positive when pointing DOWN.
	struct YawPitch
	{
		float yaw;
		float pitch;
	};

	[[nodiscard]] inline YawPitch AnglesFromDirection(const Vec3& dir) noexcept
	{
		const Vec3 d = Normalized(dir);
		return { std::atan2(d.x, d.y), -std::asin(std::clamp(d.z, -1.0f, 1.0f)) };
	}

	// ---- Long Fall Boots ------------------------------------------------------------------------
	// The boots' perk uses the vanilla "Mod Falling Damage" entry point with Multiply Value (as the
	// Heavy Armor perk Cushioned does), so the engine computes fall damage as usual and multiplies
	// it by this factor. Input is the INI/menu value: percent of fall damage removed. Out-of-range
	// values clamp to 0..100 %; NaN counts as 0 % (no change), so a bad INI value never heals or
	// amplifies a fall.
	[[nodiscard]] inline float FallDamageMultiplier(float reductionPercent) noexcept
	{
		if (!(reductionPercent > 0.0f)) {  // also catches NaN
			return 1.0f;
		}
		return 1.0f - std::min(reductionPercent, 100.0f) / 100.0f;
	}
}
