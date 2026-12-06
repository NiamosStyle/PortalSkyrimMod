// Unit checks for src/ward/math.h. No framework: every check prints, failures set the exit code.
// Built as its own executable (no CommonLib), registered with CTest.

#include "ward/math.h"

#include <cstdio>

using namespace ward;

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

	bool Near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; }
	bool Near(const Vec3& a, const Vec3& b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

	// The default ward of the tests: centred at the origin, facing north, 70 units (1 m), hemisphere.
	Cap NorthWard(float radius = 70.0f, float halfAngleDeg = 90.0f)
	{
		return { { 0, 0, 0 }, { 0, 1, 0 }, radius, CosHalfAngleFromDegrees(halfAngleDeg) };
	}

	const Vec3 kVels[] = {
		{ 0, -1000, 0 }, { 300, -900, 50 }, { -2500, -10, 400 }, { 1, 2, 3 }, { -7, 0.5f, -1200 }, { 0, 0, 0 },
	};
	const Vec3 kNormals[] = {
		{ 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 }, { 0.6f, 0.8f, 0 }, { 0.48f, 0.6f, 0.64f }, { -0.36f, 0.48f, 0.8f },
	};
}

void TestReflect()
{
	Check(Near(Reflect({ 0, -10, 0 }, { 0, 1, 0 }), { 0, 10, 0 }), "reflect: head-on hit comes straight back");
	Check(Near(Reflect({ 1, -1, 0 }, { 0, 1, 0 }), { 1, 1, 0 }), "reflect: 45 degree hit leaves at 45 degrees on the other side");
	Check(Near(Reflect({ 5, 0, 3 }, { 0, 1, 0 }), { 5, 0, 3 }), "reflect: motion along the surface is unchanged");

	bool speed = true, twice = true, normalFlips = true, tangentKept = true;
	for (const auto& v : kVels) {
		for (const auto& n0 : kNormals) {
			const Vec3 n = Normalized(n0);
			const Vec3 r = Reflect(v, n);
			speed &= Near(Length(r), Length(v), 1e-2f);
			twice &= Near(Reflect(r, n), v, 1e-2f);
			normalFlips &= Near(Dot(r, n), -Dot(v, n), 1e-2f);
			tangentKept &= Near(r - n * Dot(r, n), v - n * Dot(v, n), 1e-2f);
		}
	}
	Check(speed, "reflect: speed preserved (all samples)");
	Check(twice, "reflect: reflecting twice gives the original velocity");
	Check(normalFlips, "reflect: normal component flips sign");
	Check(tangentKept, "reflect: tangential component kept");
}

void TestDirectionFromAngles()
{
	Check(Near(DirectionFromAngles(0, 0), { 0, 1, 0 }), "angles: yaw 0, pitch 0 looks north (+Y)");
	Check(Near(DirectionFromAngles(0, kPi / 2), { 1, 0, 0 }), "angles: yaw 90 deg looks east (+X)");
	Check(Near(DirectionFromAngles(0, kPi), { 0, -1, 0 }), "angles: yaw 180 deg looks south");
	Check(Near(DirectionFromAngles(kPi / 6, 0), { 0, 0.8660f, -0.5f }), "angles: positive pitch looks DOWN (30 deg)");
	Check(Near(DirectionFromAngles(-kPi / 6, kPi / 2), { 0.8660f, 0, 0.5f }), "angles: negative pitch looks up");
	Check(Near(Length(DirectionFromAngles(0.7f, -2.1f)), 1.0f), "angles: result is a unit vector");
}

void TestCapHits()
{
	const Cap w = NorthWard();

	// Head-on from the front.
	Hit h = SegmentEntersCap(w, { 0, 200, 0 }, { 0, 0, 0 });
	Check(h.hit, "cap: head-on from the front hits");
	Check(Near(h.point, { 0, 70, 0 }), "cap: head-on hit point is on the surface (0,70,0)");
	Check(Near(h.normal, { 0, 1, 0 }), "cap: head-on normal points out (+Y)");
	Check(Near(h.t, 130.0f / 200.0f), "cap: head-on t = 130/200");

	// Off-centre: path at x = R/2 parallel to -Y.
	h = SegmentEntersCap(w, { 35, 300, 0 }, { 35, -300, 0 });
	Check(h.hit && Near(h.point, { 35, 60.6218f, 0 }), "cap: off-centre hit at (35, 60.62, 0)");
	Check(Near(h.normal, { 0.5f, 0.8660f, 0 }), "cap: off-centre normal (0.5, 0.866, 0)");

	// From behind the caster: enters through the open back of the hemisphere.
	Check(!SegmentEntersCap(w, { 0, -200, 0 }, { 0, 0, 0 }).hit, "cap: from behind is NOT a hit (open back)");
	// Exactly from the side, just in front of / just behind the hemisphere's rim.
	Check(SegmentEntersCap(w, { 200, 2, 0 }, { -200, 2, 0 }).hit, "cap: from the side, 2 units in front of the rim, hits");
	Check(!SegmentEntersCap(w, { 200, -2, 0 }, { -200, -2, 0 }).hit, "cap: from the side, 2 units behind the rim, misses");
	// Narrower cap: 45 deg half-angle rejects a hit 60 deg off-axis.
	{
		const Cap  narrow = NorthWard(70.0f, 45.0f);
		const Vec3 p60{ 70.0f * 0.8660f, 70.0f * 0.5f, 0 };  // on the sphere, 60 deg from facing
		const Vec3 out = p60 * 3.0f;
		Check(!SegmentEntersCap(narrow, out, Vec3{}, 0).hit, "cap: 45 deg cap rejects a hit 60 deg off-axis");
		Check(SegmentEntersCap(w, out, Vec3{}, 0).hit, "cap: hemisphere accepts the same 60 deg hit");
	}

	// Misses and short steps.
	Check(!SegmentEntersCap(w, { 80, 200, 0 }, { 80, -200, 0 }).hit, "cap: path passing 80 units off-centre misses a 70 unit ward");
	Check(!SegmentEntersCap(w, { 0, 200, 0 }, { 0, 100, 0 }).hit, "cap: step ending before the surface does not hit yet");
	Check(!SegmentEntersCap(w, { 0, 200, 0 }, { 0, 300, 0 }).hit, "cap: moving away does not hit");
	Check(!SegmentEntersCap(w, { 0, 200, 0 }, { 0, 200, 0 }).hit, "cap: zero-length step does not hit");

	// Starting inside: the caster's own projectile, or a point-blank shot.
	Check(!SegmentEntersCap(w, { 0, 10, 0 }, { 0, 500, 0 }).hit, "cap: projectile leaving from inside (own cast) is not a hit");
	Check(!SegmentEntersCap(w, { 0, 30, 0 }, { 0, -30, 0 }).hit, "cap: projectile already inside is not a hit");

	// Inflated by the projectile's collision radius.
	h = SegmentEntersCap(w, { 0, 200, 0 }, { 0, 0, 0 }, 10.0f);
	Check(h.hit && Near(h.point, { 0, 80, 0 }), "cap: projectile radius 10 hits 10 units earlier (y = 80)");
	Check(SegmentEntersCap(w, { 75, 200, 0 }, { 75, -200, 0 }, 10.0f).hit, "cap: projectile radius 10 grazes a path 75 units off-centre");

	// Offset centre and tilted facing.
	{
		const Cap  c{ { 100, 200, 120 }, Normalized({ 1, 1, 0 }), 70.0f, 0.0f };
		const Vec3 dir = Normalized({ 1, 1, 0 });
		h = SegmentEntersCap(c, c.center + dir * 300.0f, c.center);
		Check(h.hit && Near(h.point, c.center + dir * 70.0f, 1e-2f), "cap: offset centre + diagonal facing, head-on hit");
	}
}

void TestBounce()
{
	const Cap   w = NorthWard();
	const float dt = 1.0f / 60.0f;

	// Head-on: comes straight back, placed outside.
	{
		const Vec3   v{ 0, -3000, 0 };
		const Hit    h = SegmentEntersCap(w, { 0, 120, 0 }, Vec3{ 0, 120, 0 } + v * dt);
		const Bounce b = BounceOff(h, v, 10.0f);
		Check(h.hit, "bounce: head-on hit detected within one 60 fps step");
		Check(Near(b.velocity, { 0, 3000, 0 }), "bounce: head-on goes straight back at the same speed");
		Check(Near(b.position, { 0, 80, 0 }), "bounce: placed 10 units outside the surface along the normal");
		Check(Length(b.position - w.center) > w.radius, "bounce: placed outside the ward");
		Check(!SegmentEntersCap(w, b.position, b.position + b.velocity * dt).hit, "bounce: next step cannot re-hit the ward");
	}

	// Angled hit at x = R/2: leaves along (0.866, 0.5, 0) * speed.
	{
		const Vec3   v{ 0, -2000, 0 };
		const Hit    h = SegmentEntersCap(w, { 35, 90, 0 }, Vec3{ 35, 90, 0 } + v * dt);
		const Bounce b = BounceOff(h, v, 5.0f);
		Check(h.hit, "bounce: angled hit detected within one 60 fps step");
		Check(Near(Normalized(b.velocity), { 0.8660f, 0.5f, 0 }), "bounce: angled hit leaves at the mirror angle");
		Check(Near(Length(b.velocity), 2000.0f, 0.1f), "bounce: angled hit keeps its speed");
		Check(Dot(b.velocity, h.normal) > 0, "bounce: leaves moving away from the ward");
		Check(Near(Length(b.position - w.center), 75.0f), "bounce: placed radius + clearance from the centre");
		Check(!SegmentEntersCap(w, b.position, b.position + b.velocity * dt).hit, "bounce: angled exit cannot re-hit");
	}

	// Sweep: many paths and speeds; every reflected projectile leaves outward, same speed, never re-hits.
	{
		bool allOut = true, allSpeed = true, noRehit = true, outside = true;
		int  hits = 0, paths = 0;
		for (int ix = -6; ix <= 6; ++ix) {
			for (int iz = -6; iz <= 6; ++iz) {
				for (const float speed : { 800.0f, 2500.0f, 6000.0f }) {
					++paths;
					const Vec3 dir = Normalized({ -0.3f * ix / 6.0f, -1.0f, 0.2f * iz / 6.0f });
					const Vec3 p0{ ix * 10.0f, 400.0f, iz * 10.0f };
					const Vec3 v = dir * speed;
					const Hit  h = SegmentEntersCap(w, p0, p0 + dir * 1000.0f, 8.0f);  // long probe: find the entry
					if (!h.hit) {
						continue;
					}
					++hits;
					const Bounce b = BounceOff(h, v, 10.0f);
					allOut &= Dot(b.velocity, h.normal) > 0;
					allSpeed &= Near(Length(b.velocity), speed, speed * 1e-4f);
					outside &= Length(b.position - w.center) > w.radius + 8.0f;
					noRehit &= !SegmentEntersCap(w, b.position, b.position + b.velocity * dt, 8.0f).hit;
				}
			}
		}
		std::printf("      (sweep: %d of %d paths hit)\n", hits, paths);
		Check(hits >= 200, "bounce sweep: at least 200 of the test paths hit the ward (sample is meaningful)");
		Check(allOut, "bounce sweep: every reflection leaves outward");
		Check(allSpeed, "bounce sweep: every reflection keeps its speed");
		Check(outside, "bounce sweep: every reflection is placed outside the inflated ward");
		Check(noRehit, "bounce sweep: no reflection re-hits the ward on its next step");
	}

	// Grazing (tangential) hit: never leaves moving inwards.
	{
		const Hit    h{ true, 0.5f, { 70, 0, 0 }, { 1, 0, 0 } };
		const Bounce b = BounceOff(h, { -1, -1000, 0 }, 10.0f);
		Check(Dot(b.velocity, h.normal) >= 0, "bounce: near-tangential hit does not turn inwards");
		Check(Near(Length(b.velocity), Length(Vec3{ -1, -1000, 0 }), 0.01f), "bounce: near-tangential hit keeps its speed");
	}
}

void TestPrediction()
{
	const Vec3 v{ 0, -3000, 0 };
	Check(Near(PredictedStep(v, 1.0f / 60.0f, 1.5f), { 0, -75, 0 }), "predict: 60 fps step x1.5 lookahead = 75 units");
	Check(Near(PredictedStep(v, 0.0f, 1.0f), { 0, -100, 0 }), "predict: zero dt falls back to 1/30 s");
	Check(Near(PredictedStep(v, -1.0f, 1.0f), { 0, -100, 0 }), "predict: negative dt falls back to 1/30 s");
	Check(Near(PredictedStep(v, 5.0f, 1.0f), { 0, -100, 0 }), "predict: absurd dt falls back to 1/30 s");
	Check(Near(PredictedStep(v, 1.0f / 60.0f, 0.2f), { 0, -50, 0 }), "predict: lookahead below 1 is treated as 1");

	// A fast arrow (~5000 u/s) at 30 fps is caught the frame BEFORE it would reach the caster's body.
	const Cap  w = NorthWard();
	const Vec3 arrow{ 0, -5000, 0 };
	const Vec3 p0{ 0, 150, 0 };  // 150 units out; one 30 fps frame later it would be at -17 (in the body)
	Check(SegmentEntersCap(w, p0, p0 + PredictedStep(arrow, 1.0f / 30.0f, 1.5f)).hit, "predict: 5000 u/s arrow at 30 fps is caught before it reaches the body");
}

void TestCosHalfAngle()
{
	Check(Near(CosHalfAngleFromDegrees(90.0f), 0.0f), "cap angle: 90 deg = hemisphere (cos 0)");
	Check(Near(CosHalfAngleFromDegrees(60.0f), 0.5f), "cap angle: 60 deg -> 0.5");
	Check(Near(CosHalfAngleFromDegrees(180.0f), -1.0f), "cap angle: 180 deg = full sphere");
	Check(Near(CosHalfAngleFromDegrees(500.0f), -1.0f), "cap angle: clamped above 180");
	Check(CosHalfAngleFromDegrees(-5.0f) > 0.99f, "cap angle: clamped below 1 deg");
}

int main()
{
	TestReflect();
	TestDirectionFromAngles();
	TestCapHits();
	TestBounce();
	TestPrediction();
	TestCosHalfAngle();
	std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
	return g_failures == 0 ? 0 : 1;
}
