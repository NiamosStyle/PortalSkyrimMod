// Unit checks for src/portal/math.h. No framework: every check prints, failures set the exit code.
// Built as its own executable (no CommonLib), registered with CTest.

#include "portal/math.h"

#include <cstdio>
#include <limits>
#include <numbers>

using namespace portal;

namespace
{
	int g_failures = 0;
	int g_checks = 0;

	void Check(bool ok, const char* what)
	{
		++g_checks;
		if (!ok) {
			++g_failures;
		}
		std::printf("%s  %s\n", ok ? "pass" : "FAIL", what);
	}

	bool Near(float a, float b, float eps = 1e-4f) { return std::abs(a - b) <= eps; }
	bool Near(const Vec3& a, const Vec3& b, float eps = 1e-4f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

	bool Orthonormal(const Basis& b)
	{
		return Near(Length(b.right), 1) && Near(Length(b.up), 1) && Near(Length(b.forward), 1) &&
		       Near(Dot(b.right, b.up), 0) && Near(Dot(b.right, b.forward), 0) && Near(Dot(b.up, b.forward), 0);
	}

	// Sample directions covering walls, floor, ceiling and oblique cases.
	const Vec3 kDirs[] = {
		{ 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 },
		{ 1, 1, 0 }, { 0.3f, -0.8f, 0.5f }, { -0.2f, 0.1f, -0.97f }, { 0.001f, 0.0f, 1.0f }, { 3, -4, 12 },
	};
}

void TestFacingBasis()
{
	bool allOrtho = true, allForward = true;
	for (const auto& d : kDirs) {
		const Basis b = FacingBasis(d);
		allOrtho &= Orthonormal(b);
		allForward &= Near(b.forward, Normalized(d));
	}
	// Wall facing: up must be world up exactly.
	const bool uprightUp = Near(FacingBasis({ 1, 0, 0 }).up, { 0, 0, 1 }) && Near(FacingBasis({ 0, -1, 0 }).up, { 0, 0, 1 });
	Check(allOrtho, "facing basis: orthonormal for walls, floors, ceilings, oblique");
	Check(allForward, "facing basis: forward == normalized input direction");
	Check(uprightUp, "facing basis: a wall-facing sphere has world-up as its up axis");
	// Same handedness for every direction (so BasisToBasis is always a proper rotation).
	const float d0 = Determinant(Mat3{ FacingBasis(kDirs[0]).right, FacingBasis(kDirs[0]).up, FacingBasis(kDirs[0]).forward });
	bool sameHand = true;
	for (const auto& d : kDirs) {
		const Basis b = FacingBasis(d);
		sameHand &= Near(Determinant(Mat3{ b.right, b.up, b.forward }), d0);
	}
	Check(sameHand, "facing basis: same handedness for every direction");
	Check(Near(FacingBasis({ 0, 0, 0 }).forward, { 0, 1, 0 }), "facing basis: zero direction falls back to north, no NaN");
}

void TestRotation()
{
	bool proper = true, speedKept = true, headOn = true;
	const Vec3 vs[] = { { 0, 0, -980 }, { 300, -200, 50 }, { -1, 2, 3 }, { 0, 0, 0 } };
	for (const auto& a : kDirs) {
		for (const auto& b : kDirs) {
			const Mat3 R = PortalRotation(a, b);
			proper &= Near(Determinant(R), 1.0f, 1e-3f);
			for (const auto& v : vs) {
				speedKept &= Near(Length(R * v), Length(v), 1e-2f);
			}
			// Entering A head-on (moving against A's facing) exits B straight out along B's facing.
			const Vec3 in = Normalized(a) * -500.0f;
			headOn &= Near(R * in, Normalized(b) * 500.0f, 1e-2f);
		}
	}
	Check(proper, "rotation: always a proper rotation (det = +1), all facing pairs");
	Check(speedKept, "rotation: speed magnitude unchanged");
	Check(headOn, "rotation: head-on entry exits straight out of B");

	// Worked example: wall portal facing east (+X), floor portal facing up (+Z).
	// Running west into the wall at 10 -> shoot straight up at 10.
	Check(Near(TransformVelocity({ -10, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 }), { 0, 0, 10 }), "rotation: wall(+X) -> floor(+Z): west 10 becomes up 10");
	// Falling into a floor portal (facing up) and exiting a wall portal facing north: fly north.
	Check(Near(TransformVelocity({ 0, 0, -50 }, { 0, 0, 1 }, { 0, 1, 0 }), { 0, 50, 0 }), "rotation: floor(+Z) -> wall(+Y): falling 50 becomes north 50");
	// Two wall portals facing the same way: walking in, you come out turned around (180 deg yaw).
	Check(Near(TransformVelocity({ -10, 3, 0 }, { 1, 0, 0 }, { 1, 0, 0 }), { 10, -3, 0 }), "rotation: parallel walls: velocity yawed 180 deg");
	// Lateral component is carried over: strafing right while entering keeps a rightward drift.
	const Basis inA = FacingBasis(Vec3{ -1, 0, 0 });
	const Basis outB = FacingBasis(Vec3{ 0, 1, 0 });
	const Vec3  v = inA.forward * 5 + inA.right * 2 + inA.up * 1;
	Check(Near(TransformVelocity(v, { 1, 0, 0 }, { 0, 1, 0 }), outB.forward * 5 + outB.right * 2 + outB.up * 1),
		"rotation: forward/right/up components map to B's forward/right/up");
}

void TestClamp()
{
	Check(Near(ClampSpeed({ 3, 4, 0 }, 100), { 3, 4, 0 }), "clamp: under the limit is unchanged");
	Check(Near(Length(ClampSpeed({ 3000, 4000, 0 }, 4200)), 4200, 1e-2f), "clamp: over the limit is scaled to exactly the limit");
	Check(Near(Normalized(ClampSpeed({ 3000, 4000, 0 }, 4200)), Normalized({ 3000, 4000, 0 })), "clamp: direction preserved");
	Check(Near(ClampSpeed({ 0, 0, 0 }, 4200), { 0, 0, 0 }), "clamp: zero stays zero (no NaN)");
	Check(Near(ClampSpeed({ 5, 5, 5 }, 0), { 0, 0, 0 }), "clamp: limit 0 stops the entity");
	Check(Near(Length(ClampSpeed({ 4200, 0, 0 }, 4200)), 4200), "clamp: exactly at the limit is unchanged");
}

void TestCrossing()
{
	const Vec3  c{ 0, 0, 0 };
	const float r = 63.0f;
	Check(SegmentCrossesSphere({ -200, 0, 0 }, { 200, 0, 0 }, c, r), "crossing: passes straight through");
	Check(SegmentCrossesSphere({ -200, 0, 0 }, { -10, 0, 0 }, c, r), "crossing: ends inside");
	Check(!SegmentCrossesSphere({ 10, 0, 0 }, { 300, 0, 0 }, c, r), "crossing: starts inside is not an entry");
	Check(!SegmentCrossesSphere({ -200, 100, 0 }, { 200, 100, 0 }, c, r), "crossing: misses to the side");
	Check(SegmentCrossesSphere({ -200, 63, 0 }, { 200, 63, 0 }, c, r), "crossing: grazing tangent counts");
	Check(!SegmentCrossesSphere({ -200, 0, 0 }, { -100, 0, 0 }, c, r), "crossing: stops short");
	Check(!SegmentCrossesSphere({ -200, 0, 0 }, { -200, 0, 0 }, c, r), "crossing: zero-length outside");
	// Fast projectile: 5000 u/s at 30 fps = 167 units per frame, larger than the sphere diameter.
	Check(SegmentCrossesSphere({ -100, 5, 0 }, { 67, 5, 0 }, c, r), "crossing: tunnelling fast mover is caught");
}

void TestPlacementFacing()
{
	Check(Near(PlacementFacing(true, { 0, 0, 1 }, { 0, 0, 0 }, { 500, 0, 0 }), { 0, 0, 1 }), "facing: surface hit uses the normal");
	Check(Near(PlacementFacing(false, { 0, 0, 1 }, { 0, 0, 0 }, { 500, 0, 0 }), { 1, 0, 0 }), "facing: open air faces the caster");
	Check(Near(PlacementFacing(true, { 0, 0, 0 }, { 0, 0, 0 }, { 0, -300, 0 }), { 0, -1, 0 }), "facing: missing normal falls back to caster");
	Check(Near(PlacementFacing(false, {}, { 1, 1, 1 }, { 1, 1, 1 }), { 0, 0, 1 }), "facing: caster at the sphere -> world up, no NaN");
}

void TestAngles()
{
	const float pi = std::numbers::pi_v<float>;
	Check(Near(AnglesFromDirection({ 0, 1, 0 }).yaw, 0) && Near(AnglesFromDirection({ 0, 1, 0 }).pitch, 0), "angles: north = yaw 0, pitch 0");
	Check(Near(AnglesFromDirection({ 1, 0, 0 }).yaw, pi / 2), "angles: east = yaw +90 deg (clockwise)");
	Check(Near(AnglesFromDirection({ 0, 0, -1 }).pitch, pi / 2), "angles: straight down = pitch +90 deg");
}

void TestExitVelocity()
{
	// Speeds are in the hundreds of units/s: compare with a 0.01 tolerance.
	const auto NearL = [](const auto& x, const auto& y) { return Near(x, y, 0.01f); };
	const Vec3 up{ 0, 0, 1 }, wallE{ 1, 0, 0 };
	// Options off == the spec rule.
	const Vec3 v{ 0, 300, -50 };
	Check(NearL(ExitVelocity(v, up, wallE, false, 0.0f, 1e6f), ClampSpeed(TransformVelocity(v, up, wallE), 1e6f)), "exit: options off = spec rule");
	// Straight out: walking sideways across a floor sphere leaves a wall sphere straight out, same speed.
	const Vec3 s = ExitVelocity({ 0, 380, 0 }, up, wallE, true, 0.0f, 1e6f);
	Check(NearL(s, Vec3{ 380, 0, 0 }), "exit: straight-out leaves along B's facing");
	Check(NearL(Length(s), 380.0f), "exit: straight-out keeps the speed");
	// Min outward: a side entry gets pushed out of B, sideways part kept.
	const Vec3 side = TransformVelocity({ 0, 380, 0 }, up, wallE);
	const Vec3 m = ExitVelocity({ 0, 380, 0 }, up, wallE, false, 200.0f, 1e6f);
	Check(NearL(Dot(m, wallE), 200.0f), "exit: min-outward raises the out component to the minimum");
	Check(NearL(m - wallE * Dot(m, wallE), side - wallE * Dot(side, wallE)), "exit: min-outward keeps the sideways part");
	// Already fast enough outward: unchanged.
	const Vec3 head = ExitVelocity({ 0, 0, -500 }, up, wallE, false, 200.0f, 1e6f);
	Check(NearL(head, TransformVelocity({ 0, 0, -500 }, up, wallE)), "exit: min-outward leaves a fast head-on exit alone");
	// Clamp still applies after the options.
	Check(Length(ExitVelocity({ 0, 0, -9000 }, up, wallE, true, 0.0f, 4200.0f)) <= 4200.0f + 0.01f, "exit: result clamped to max speed");
	// Zero input + straight out = zero (no NaN).
	Check(NearL(ExitVelocity({}, up, wallE, true, 0.0f, 4200.0f), Vec3{ 0, 0, 0 }), "exit: zero speed stays zero");
}

void TestQuat()
{
	// The quaternion of every portal rotation rotates vectors exactly like the matrix does.
	bool matches = true;
	for (const auto& a : kDirs) {
		for (const auto& b : kDirs) {
			const Mat3 R = PortalRotation(a, b);
			const Quat q = QuatFromMat3(R);
			for (const auto& v : kDirs) {
				matches &= Near(Rotate(q, v), R * v, 1e-3f);
			}
		}
	}
	Check(matches, "quat: QuatFromMat3(PortalRotation) rotates like the matrix (all 121 pairs)");
	// Mul composes: (a*b) v == a (b v).
	const Quat a = QuatFromMat3(PortalRotation({ 0, 0, 1 }, { 1, 0, 0 }));
	const Quat b = QuatFromMat3(PortalRotation({ 0.3f, -0.8f, 0.5f }, { 0, -1, 0 }));
	const Vec3 v{ 3, -4, 12 };
	Check(Near(Rotate(Mul(a, b), v), Rotate(a, Rotate(b, v)), 1e-3f), "quat: Mul applies the right-hand rotation first");
	Check(Near(Rotate(Quat{}, v), v), "quat: identity leaves vectors alone");
}

void TestCompass()
{
	const auto NearL = [](const auto& x, const auto& y) { return Near(x, y, 0.01f); };
	const Vec3 floorA = Normalized({ -0.1f, 0.0f, 1.0f }), floorB = Normalized({ 0.0f, -0.2f, 1.0f });  // the two floors from the bandit test
	const Vec3 v{ 300, 400, -200 };
	const Mat3 ff = ExitRotation(floorA, floorB, v, true);
	Check(NearL(ff * v, Vec3{ 300, 400, 200 }), "compass: floor -> floor keeps the heading, down becomes up");
	Check(Near(Determinant(ff), 1.0f, 1e-3f), "compass: floor -> floor is a proper rotation (usable on ragdoll bodies)");
	Check(NearL(ExitRotation(floorA, { 0, 0, -1 }, v, true) * v, v), "compass: floor -> ceiling leaves velocity unchanged");
	Check(NearL(ExitRotation(floorA, floorB, { 0, 0, -300 }, true) * Vec3{ 0, 0, -300 }, Vec3{ 0, 0, 300 }), "compass: straight drop -> straight up");
	// Off: exactly the old rule.
	const Mat3 off = ExitRotation(floorA, floorB, v, false), old = PortalRotation(floorA, floorB);
	Check(NearL(off * v, old * v), "compass off: same as PortalRotation");
	// Floor -> wall: the floor's tilt no longer changes the result.
	const Vec3 wallE{ 1, 0, 0 };
	const Vec3 w1 = ExitRotation(Normalized({ 0.05f, 0.0f, 1.0f }), wallE, v, true) * v;
	const Vec3 w2 = ExitRotation(Normalized({ 0.0f, 0.05f, 1.0f }), wallE, v, true) * v;
	Check(Near(w1, w2, 0.05f * Length(v)), "compass: floor -> wall is stable under small floor tilts");
	Check(Near(Determinant(ExitRotation(Normalized({ 0.05f, 0.0f, 1.0f }), wallE, v, true)), 1.0f, 1e-3f), "compass: floor -> wall is a proper rotation");
	// Floor -> wall: a straight drop into a tilted floor (the 12-degree one from the game) leaves the wall horizontally.
	const Vec3 tilted = Normalized({ -0.2f, 0.1f, 1.0f });
	const Vec3 drop = ExitRotation(tilted, { 0, -1, 0 }, { 0, 0, -1000 }, true) * Vec3{ 0, 0, -1000 };
	Check(NearL(drop, Vec3{ 0, -1000, 0 }), "compass: straight drop into a tilted floor exits a wall horizontally");
	// Wall -> wall untouched.
	Check(NearL(ExitRotation(wallE, { 0, 1, 0 }, v, true) * v, PortalRotation(wallE, { 0, 1, 0 }) * v), "compass: wall -> wall unchanged");
}

void TestFallDamage()
{
	Check(Near(FallDamageMultiplier(75.0f), 0.25f), "boots: 75 % reduction -> damage x0.25 (the ESP's perk value)");
	Check(Near(FallDamageMultiplier(0.0f), 1.0f), "boots: 0 % -> unchanged damage");
	Check(Near(FallDamageMultiplier(100.0f), 0.0f), "boots: 100 % -> no fall damage");
	Check(Near(FallDamageMultiplier(50.0f), 0.5f), "boots: 50 % -> same factor as vanilla Cushioned");
	Check(Near(FallDamageMultiplier(150.0f), 0.0f) && Near(FallDamageMultiplier(-20.0f), 1.0f), "boots: out-of-range clamps to 0..100 %");
	Check(Near(FallDamageMultiplier(std::numeric_limits<float>::quiet_NaN()), 1.0f), "boots: NaN -> unchanged damage, never heals");
	// The 14 m control fall from the v1 test did 210 damage; with the boots at default that is 52.5.
	Check(Near(210.0f * FallDamageMultiplier(75.0f), 52.5f), "boots: 210 damage fall -> 52.5 with the boots");
}

void TestBodySamples()
{
	float o[3];
	Check(BodySampleOffsets(128.0f, o) == 1 && o[0] == 0.0f, "body: a human uses its centre only");
	Check(BodySampleOffsets(std::numeric_limits<float>::quiet_NaN(), o) == 1, "body: NaN height -> centre only");
	Check(BodySampleOffsets(360.0f, o) == 3 && Near(o[1], -140.0f) && Near(o[2], 140.0f), "body: a giant adds feet and head points");
	// A giant (360 units) walks over a floor sphere (centre 63 above the ground, r 63): its centre
	// (180 up) passes above it, its feet point (40 up) goes through.
	const Vec3 sphere{ 0, 0, 63 };
	const Vec3 c0{ -200, 0, 180 }, c1{ 0, 0, 180 };
	Check(!SegmentCrossesSphere(c0, c1, sphere, 63.0f), "body: giant centre misses a floor sphere");
	Check(SegmentCrossesSphere(c0 + Vec3{ 0, 0, o[1] }, c1 + Vec3{ 0, 0, o[1] }, sphere, 63.0f), "body: giant feet point enters it");
}

void TestSphereFarPoint()
{
	const Vec3 c{ 10, 20, 30 };
	const float r = 63.0f;
	Vec3 p;
	Check(SphereFarPoint(c + Vec3{ -200, 0, 0 }, { 1, 0, 0 }, c, r, p) && Near(p.x, 73.0f) && Near(p.y, 20.0f) && Near(p.z, 30.0f), "far point: straight through the middle");
	Check(SphereFarPoint(c, { 0, 0, -1 }, c, r, p) && Near(p.z, -33.0f), "far point: from the centre, straight down");
	Check(SphereFarPoint(c + Vec3{ 30, 0, 0 }, { 1, 0, 0 }, c, r, p) && Near(p.x, 73.0f), "far point: starting inside");
	Check(!SphereFarPoint(c + Vec3{ -200, 100, 0 }, { 1, 0, 0 }, c, r, p), "far point: a line that misses");
	Check(!SphereFarPoint(c + Vec3{ 200, 0, 0 }, { 1, 0, 0 }, c, r, p), "far point: the sphere is behind");
	// off-centre chord: enters at height 30 above the middle, leaves at the same height on the far side
	Check(SphereFarPoint(c + Vec3{ -100, 0, 30 }, { 1, 0, 0 }, c, r, p) && Near(p.z, 60.0f) && Near(p.x, 10.0f + std::sqrt(63.0f * 63.0f - 900.0f)), "far point: an off-centre chord");
	// linked portals: the exit in B is B's centre plus the same offset
	const Vec3 a{ 0, 0, 0 }, b{ 1000, -500, 200 };
	Check(SphereFarPoint({ -100, 0, 0 }, { 1, 0, 0 }, a, r, p) && Near((b + (p - a)).x, 1063.0f), "far point: carried to B by translation");
}

void TestSphereTangentRect()
{
	float l, r, b, t;
	// straight ahead: a square, tan(asin(R / d)) each way
	const float e = std::tan(std::asin(100.0f / 1000.0f));
	Check(SphereTangentRect({ 0, 0, 1000 }, 100.0f, 0.0f, l, r, b, t) && Near(l, -e) && Near(r, e) && Near(b, -e) && Near(t, e), "ball rect: straight ahead is a square");
	// off to the right and up: still as tall as it is wide at the same depth (no facing can flatten it)
	Check(SphereTangentRect({ 300, 0, 1000 }, 100.0f, 0.0f, l, r, b, t) && l > 0.19f && r < 0.42f && r > 0.40f && Near(t, e) && Near(b, -e), "ball rect: off to the side");
	Check(SphereTangentRect({ 0, -200, 1000 }, 100.0f, 0.0f, l, r, b, t) && t < -0.09f && b > -0.31f && Near(r, e), "ball rect: below the middle");
	// the rect always holds the ball's centre and both outline points
	Check(SphereTangentRect({ 500, 250, 700 }, 114.0f, 0.0f, l, r, b, t) && l < 500.0f / 700.0f && r > 500.0f / 700.0f && b < 250.0f / 700.0f && t > 250.0f / 700.0f, "ball rect: holds the centre");
	// the lens: wider by tan of the extra angle
	Check(SphereTangentRect({ 0, 0, 1000 }, 100.0f, 0.2f, l, r, b, t) && Near(r, std::tan(std::asin(0.1f) + 0.2f)) && Near(b, -r), "ball rect: widened by the lens");
	Check(!SphereTangentRect({ 0, 0, 50 }, 100.0f, 0.0f, l, r, b, t), "ball rect: camera inside the ball");
	Check(!SphereTangentRect({ 0, 0, -1000 }, 100.0f, 0.0f, l, r, b, t), "ball rect: ball behind the camera");
	Check(!SphereTangentRect({ 5000, 0, -1000 }, 100.0f, 0.0f, l, r, b, t), "ball rect: ball beside the camera");
	// close and partly beside the camera: the far side is open-ended, the near side is not
	Check(SphereTangentRect({ 150, 0, 20 }, 100.0f, 0.0f, l, r, b, t) && r == kTangentAll && l < 150.0f / 20.0f && l > 0.0f, "ball rect: reaching past the edge of sight");
}

int main()
{
	TestSphereTangentRect();
	TestSphereFarPoint();
	TestBodySamples();
	TestFallDamage();
	TestQuat();
	TestCompass();
	TestFacingBasis();
	TestRotation();
	TestClamp();
	TestCrossing();
	TestPlacementFacing();
	TestAngles();
	TestExitVelocity();
	std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
