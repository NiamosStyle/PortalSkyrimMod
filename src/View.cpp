#include "View.h"

#include "HookOwner.h"
#include "Portals.h"
#include "Settings.h"

#include <MinHook.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <unordered_map>
#include <d3d11.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <intrin.h>
#include <wrl/client.h>

namespace ps::View
{
	using Microsoft::WRL::ComPtr;
	using portal::Vec3;

	namespace
	{
		// ---- engine entry points (Address Library ids; the first bytes are checked before hooking) ----
		// Every id in this file is written in the AE (1.6+) numbering. Id() gives the 1.5.97 id of the same function or
		// global; each pair was matched on the code itself (2026-12-08; tools/re/port_ids.py and port_callee.py, method and
		// evidence in docs/VERSIONS.md): functions by their instruction streams (similarity 0.72-1.00, and where low, by
		// reading both), vtable slots for virtuals, and globals by the 1.5.97 instruction that stands where the AE one
		// reads them. 0 = not mapped (only the cull-test tools' ids; those tools are off on 1.5.97).
		std::uint64_t Id(std::uint64_t a_ae)
		{
			if (REL::Module::IsAE()) {
				return a_ae;
			}
			switch (a_ae) {
			case 36559: return 35560;     // frame function (identical start)
			case 107142: return 100424;   // Main::RenderWorld (0.85)
			case 77520: return 75711;     // State::BuildCameraStateData (identical start)
			case 70307: return 68956;     // NiNode::OnVisible (vtable slot 0x34, identical start)
			case 106584: return 99939;    // accumulator water stage (0.93, identical start)
			case 77453: return 75654;     // set render target (0.95)
			case 77240: return 75455;     // viewport (1.00)
			case 77454: return 75647;     // set depth target (1.00)
			case 77247: return 75462;     // apply state (1.00)
			case 70641: return 69271;     // NiCamera update
			case 106919: return 100211;   // culling context constructor (1.00)
			case 106921: return 100213;   // BSCullingProcess::Process (0.77)
			case 106436: return 99789;    // submit accumulator (1.5.97: a start + finish wrapper)
			case 106437: return 99790;    // start accumulating (1.00)
			case 77503: return 75694;     // set camera data (lookup / build / apply, as on AE)
			case 77258: return 75472;     // upload frame constants (1.00)
			case 105637: return 98984;    // fog property for an index (1.00)
			case 411451: return 524970;   // render target manager (global)
			case 411393: return 524907;   // renderer (global)
			case 390951: return 513211;   // ShadowSceneNode* (global)
			case 388819: return 524773;   // state words (globals: same spacing -0x88 / 0 / +4 / +0x14 as on AE)
			case 388840: return 524794;
			case 388841: return 524795;
			case 388845: return 524799;
			case 414746: return 527793;   // secondary-view switch (global)
			case 411479: return 524998;   // camera state (global)
			case 411490: return 525009;   // frame constants open (global)
			case 390982: return 513241;   // fog property index (global)
			case 390973: return 513233;   // fog fade (global)
			default: return 0;
			}
		}

		struct HookSpec
		{
			const char*                 name;
			std::uint64_t               id;
			std::array<std::uint8_t, 16> prologue;
			std::array<std::uint8_t, 16> sePrologue{};  // 1.5.97's first bytes where they differ; all zero = the same
			// May hook on top of another mod's jump (see ChainedOwner). Only for a detour that calls the original
			// first and then just adjusts its result: the order then doesn't matter to us or to the other mod.
			bool chainable{ false };
		};
		constexpr HookSpec kFrame{ "frame function", 36559, { 0x48, 0x8B, 0xC4, 0x89, 0x50, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41 } };
		constexpr HookSpec kRenderWorld{ "Main::RenderWorld", 107142, { 0x48, 0x8B, 0xC4, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0x40, 0x01 },
			{ 0x40, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0xC0, 0x00, 0x00, 0x00, 0x48 } };
		// Chainable (2026-12-10): Community Shaders 2.0.x hooks this function on 1.5.97 (and likely 1.6.1170), and
		// Hook_Build only calls the original and then patches the entry for our own camera.
		constexpr HookSpec kBuild{ "State::BuildCameraStateData", 77520, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x68, 0x10, 0x48, 0x89, 0x70, 0x18, 0x48 }, {}, true };

		// The accumulator's stage after the solid geometry: decals, then water, then the blended things. Hooked only
		// to take the copies water refracts (colour and depth so far) at the moment the engine takes its own.
		constexpr HookSpec kNodeOnVisible{ "NiNode::OnVisible", 70307, { 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20 } };
		constexpr HookSpec kWaterStage{ "accumulator water stage", 106584, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57 } };

		// Called, not hooked.
		constexpr std::uint64_t kIdSetRT = 77453;         // (manager, slot, target, mode, flag)
		constexpr std::uint64_t kIdViewport = 77240;      // (renderer, 0, 0, true)
		constexpr std::uint64_t kIdSetDepth = 77454;      // (manager, depth target, mode, 0, false)
		constexpr std::uint64_t kIdApplyState = 77247;    // (renderer, false)
		constexpr std::uint64_t kIdCamUpdate = 70641;     // NiCamera update after moving the copy
		constexpr std::uint64_t kIdCtxCtor = 106919;      // BSCullingProcess context constructor
		constexpr std::uint64_t kIdCull = 106921;         // BSCullingProcess::Process
		constexpr std::uint64_t kIdSubmit = 106436;       // Renderer::SubmitAccumulator
		constexpr std::uint64_t kIdStartAccumulating = 106437;  // Renderer::StartAccumulating (camera, accumulator, flags)
		constexpr std::uint64_t kIdManager = 411451;      // render target manager (global)
		constexpr std::uint64_t kIdRenderer = 411393;     // renderer (global)
		constexpr std::uint64_t kIdSceneNode = 390951;    // global holding the ShadowSceneNode*
		constexpr std::uint64_t kIdShadowState = 388819;  // state words poked around a submit
		constexpr std::uint64_t kIdState88 = 388840;
		constexpr std::uint64_t kIdState8c = 388841;
		constexpr std::uint64_t kIdState9c = 388845;
		// The engine's own switch for a view that is not the screen's (it sets it to 1 around such a render and puts
		// it back). Read in two places: when water geometry is collected (1: the simple distant-water technique), and
		// when water is drawn (1: straight into the colour target; 0: into kRAW_WATER, followed by a blend with last
		// frame's water that uses the real view's motion and mask).
		constexpr std::uint64_t kIdSecondaryView = 414746;
		// The per-frame shader constants (the camera's matrices and position; constant buffer slot 12 of every shader)
		// are uploaded by id 77258 from the camera data id 77503 has made current, but only while the byte at
		// id 411490 is set, which the engine does between its frame begin and frame end. The passes run before the
		// frame begins, so without help every draw in a picture saw the REAL view's camera there (draw trace of
		// 2026-11-16: slot 12 identical in a pass and in the real frame). Most shaders place their vertices with
		// per-draw matrices and never showed it; water turns the depth buffer into a distance with these and lost
		// its reflection, sparkle and fog.
		constexpr std::uint64_t kIdSetCameraData = 77503;    // (state, camera, flags)
		constexpr std::uint64_t kIdCameraState = 411479;     // the state object it takes
		constexpr std::uint64_t kIdUploadFrameConstants = 77258;  // (renderer, flags)
		constexpr std::uint64_t kIdFrameConstantsOpen = 411490;

		using SetRT_t = void (*)(void*, std::uint32_t, std::int32_t, std::uint32_t, bool);
		using SetDS_t = void (*)(void*, std::int32_t, std::uint32_t, std::uint32_t, bool);
		using Viewport_t = void (*)(void*, std::uint32_t, std::uint32_t, bool);
		using ApplyState_t = void (*)(void*, bool);
		using CtxCtor_t = void* (*)(void*);
		using CamUpdate_t = void (*)(void*);
		using Cull_t = void (*)(void*, std::uint64_t, std::uint64_t);
		using Submit_t = void (*)(void*, void*, std::uint64_t);
		using StartAcc_t = void (*)(void*, void*);
		using Frame_t = std::uint64_t (*)(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);
		using RenderWorld_t = void (*)(bool);
		using Build_t = void (*)(void*, void*, const void*, bool, std::uint64_t);
		using WaterStage_t = void (*)(void*, std::uint32_t);
		using SetCameraData_t = void (*)(void*, void*, std::uint32_t);
		using UploadFrameConstants_t = void (*)(void*, std::uint32_t);

		constexpr std::int32_t  kMainRT = 1;      // render target table: main HDR colour
		constexpr std::int32_t  kMainDepth = 0;   // depth target table: main depth
		constexpr std::uint32_t kTargetMode = 3;  // what the engine passes for its own passes
		constexpr std::uint64_t kSubmitFlags = 0x51;      // the colour pass
		// The engine draws the world twice: a depth pre-pass (a second accumulator in render mode 12, the utility
		// shader with the alpha tests: tree LOD cards, grass, leaves get their cutouts there), then the colour pass
		// with an equal-depth test and no alpha test of its own. Without the pre-pass the cards are solid boxes.
		constexpr std::uint64_t kPreStartFlags = 0x21;
		constexpr std::uint64_t kPreSubmitFlags = 0x35;
		constexpr std::uint32_t kPreRenderMode = 12;
		constexpr float         kAnimRadius = 3500.0f;  // units: actors this close to a sphere are kept animated (see KeepActorsAnimated)
		constexpr float         kEmptyR = 0.0173f, kEmptyG = 0.0031f, kEmptyB = 0.0229f;  // what the picture is cleared to; the shader treats it as transparent
		constexpr float         kParallax = 0.3f;    // how much of your sideways movement the camera at the exit follows
		constexpr float         kMaxPitchGain = 0.5f;  // the carried view may be this much steeper (sine of the pitch) than the real one
		constexpr float         kMaxLateral = 2.0f;  // ... at most this many sphere radii from its centre

		Frame_t       g_origFrame{ nullptr };
		RenderWorld_t g_origRenderWorld{ nullptr };
		Build_t       g_origBuild{ nullptr };
		WaterStage_t  g_origWaterStage{ nullptr };  // null: not hooked

		// Set around a pass's colour submit: the water stage hook then gives the water this picture's own solid scene
		// to refract, inside box, and its depth.
		struct StageCopy
		{
			bool       active{ false };
			D3D11_RECT box{};
			int        done{ 0 };
			bool       waterDepthTaken{ false };  // kPOST_ZPREPASS_COPY already holds this pass's pre-pass depth: leave it
		};
		StageCopy g_stage;
		bool      g_frameOpenHeld{ false };  // a pass is holding the "frame constants may be uploaded" byte on

		bool g_disabled{ false };
		int  g_exceptions{ 0 };
		int  g_passes{ 0 };

		std::uint8_t*            g_cam{ nullptr };  // copy of the world camera, moved to the other portal
		RE::BSShaderAccumulator* g_acc{ nullptr };
		RE::BSShaderAccumulator* g_accPre{ nullptr };
		RE::BSShaderAccumulator* g_accOwn[2][2]{};  // test 3: [ball][colour, pre-pass]

		// Cull-bug test tools (docs/CULL-BUG.md "Test tools"). OFF for players: on only when PortalSpheres_Test.ini (next to
		// PortalSpheres.log; never shipped) says CullTests = true at game start. Off = the extra hook is not installed, the
		// Home / Print Screen keys are not read and no file is written. Read once in Install (the hook can't come later).
		bool        g_cullTestsOn{ false };
		std::string g_dumpDir;  // <SKSE log folder>/PortalSpheres_dumps/ (forward slashes, trailing slash)

		// A `Name = true` (or 1) line in PortalSpheres_Test.ini (next to PortalSpheres.log; never shipped).
		bool ReadTestSwitch(std::string_view a_name)
		{
			const auto dir = SKSE::log::log_directory();
			if (!dir) {
				return false;
			}
			std::ifstream in(*dir / "PortalSpheres_Test.ini");
			std::string   line;
			const auto    on1 = std::format("{}=true", a_name), on2 = std::format("{}=1", a_name);
			while (std::getline(in, line)) {
				if (line.starts_with(';') || line.starts_with('#')) {
					continue;
				}
				std::erase_if(line, [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
				if (line == on1 || line == on2) {
					return true;
				}
			}
			return false;
		}

		bool ReadCullTestSwitch()
		{
			const auto dir = SKSE::log::log_directory();
			if (!dir) {
				return false;
			}
			g_dumpDir = (*dir / "PortalSpheres_dumps").generic_string() + "/";
			return ReadTestSwitch("CullTests");
		}

		// TEST (2026-11-29): with both balls on screen near big water, the SECOND picture of a frame loses everything
		// above the water plane (capture 001: lake bed only at water-stage start; capture 002, one ball: fine). With
		// the cull tests on (g_cullTestsOn), Home cycles (Shift+Home back) through ways of drawing the two pictures, to find which
		// shared state carries the cut over. Remove once the cause is known.
		int        g_cullTest{ 0 };
		constexpr int kCullTestCount = 7;
		int        g_passInFrame{ 0 };  // pictures run so far this frame
		const char* CullTestName(int a_mode)
		{
			switch (a_mode) {
			case 0:
				return "normal (as released)";
			case 1:
				return "skip the blue ball's picture when both are on screen";
			case 2:
				return "draw orange first, then blue";
			case 3:
				return "each ball has its own draw lists";
			case 4:
				return "second picture uses the engine's other cull object";
			case 5:
				return "second picture: no camera-related updates in its cull";
			case 6:
				return "both pictures every frame (the old way: to make the bug happen)";
			default:
				return "?";
			}
		}

		// TEST (2026-11-30, docs/CULL-BUG.md "Next capture"): which nodes each picture's cull VISITS. NiNode::OnVisible
		// (id 70307) runs only for nodes that passed the cull test, so in a capture frame (Print Screen) every call made
		// during a picture is recorded and written to NNN_visits_<pass>.txt: node, parent, type, name, world bound, flags.
		// A bad capture (both pictures) compared with a good one of the same camera (cull test 1, blue skipped) shows the
		// first nodes the bad picture no longer visits: where the cull starts throwing the nearby world away.
		using NodeOnVisible_t = void (*)(void*, void*, std::uint32_t);
		NodeOnVisible_t      g_origNodeOnVisible{ nullptr };
		bool                 g_inPass{ false };
		bool                 g_dumping{ false };  // this frame is a capture (Print Screen, cull tests on)
		std::vector<void*>   g_visits;

		void Hook_NodeOnVisible(void* a_node, void* a_process, std::uint32_t a_arg)
		{
			if (g_inPass && g_dumping && g_visits.size() < 400000) {
				g_visits.push_back(a_node);
			}
			g_origNodeOnVisible(a_node, a_process, a_arg);
		}

		void WriteVisits(const char* a_pass);  // defined after SafeCopy (the node snapshot)

		ComPtr<ID3D11Texture2D>          g_tex[2];
		ComPtr<ID3D11ShaderResourceView> g_srv[2];
		ComPtr<ID3D11Texture2D>          g_prevTex;  // the last finished frame (HDR, with the balls in it): what a nested ball shows
		ComPtr<ID3D11ShaderResourceView> g_prevSrv;
		bool                             g_prevValid{ false };
		UINT                             g_w{ 0 }, g_h{ 0 };
		DXGI_FORMAT                      g_fmt{ DXGI_FORMAT_UNKNOWN };
		bool                             g_valid[2]{ false, false };  // this frame's picture of portal i is usable
		Vec3                             g_validFrom[2];
		std::uint64_t                    g_frame{ 0 };        // counts RenderViews calls
		std::uint64_t                    g_lastGood[2]{};     // the frame picture i was last made in
		Vec3                             g_picCam[2][3];      // fwd, up, right of the main camera picture i was made for
		int                              g_turn{ 0 };         // SeeThroughAlternate: whose turn it is when both balls want a picture
		float                            g_rect[2][4]{};  // the area (left, right, bottom, top tangents) picture i was culled for: shown by the debug marks

		// ---- small math ----
		struct Portal
		{
			Vec3  c, n, u, r;  // centre, facing, two axes in the plane
			float radius{ 0.0f };
		};

		Vec3 ToVec(const RE::NiPoint3& p) { return { p.x, p.y, p.z }; }
		RE::NiPoint3 ToNi(const Vec3& v) { return { v.x, v.y, v.z }; }

		Portal MakePortal(const Portals::Placed& a_p, float a_radius)
		{
			Portal p;
			p.c = a_p.center;
			p.n = portal::Normalized(a_p.facing, { 0.0f, 0.0f, 1.0f });
			p.u = portal::Normalized(portal::Cross(p.n, std::abs(p.n.z) < 0.9f ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f }));
			p.r = portal::Cross(p.u, p.n);
			p.radius = a_radius;
			return p;
		}

		struct CamInfo
		{
			Vec3  pos, fwd, up, right;
			float tl, tr, tb, tt, nearD, farD;
		};

		// A ball to draw: where it is and the picture it shows.
		struct BallDraw
		{
			Vec3                      center;
			float                     radius;
			ID3D11ShaderResourceView* srv;
			Vec3                      rim;
			// A ball seen inside a ball shows the last finished frame, which already holds this ball: without a
			// fade the glow of the rims would add up frame after frame and wash everything out to white.
			float gain{ 1.0f };      // what the picture is multiplied by
			float rimScale{ 1.0f };  // how much of the rim glow is drawn
			float clampMax{ 0.0f };  // the picture's brightest value; 0 = no limit; < 0 = a plain glowing orb
			bool  dbg{ false };      // debug marks (SeeThroughDebug)
			float dbgRect[4]{};      // the area the picture was rendered for
			bool  picBasis{ false };  // true: the picture was made for the camera below, not the current one
			Vec3  picFwd{}, picUp{}, picRight{};
		};
		void DrawBalls(const CamInfo& a_cam, const BallDraw* a_balls, int a_count);  // defined below
		void FogPicture(float a_picNear, float a_mainNear, float a_mainFar);         // defined below

		Vec3 RimColour(int a_color) { return a_color == 0 ? Vec3{ 0.15f, 0.5f, 2.0f } : Vec3{ 2.0f, 0.75f, 0.1f }; }

		bool ReadCamera(CamInfo& a_out)
		{
			auto* cam = RE::Main::WorldRootCamera();
			if (!cam) {
				return false;
			}
			const auto& m = cam->world.rotate.entry;
			a_out.pos = ToVec(cam->world.translate);
			a_out.fwd = portal::Normalized({ m[0][0], m[1][0], m[2][0] });
			a_out.up = portal::Normalized({ m[0][1], m[1][1], m[2][1] });
			a_out.right = portal::Normalized({ m[0][2], m[1][2], m[2][2] });
			const auto& fr = cam->GetRuntimeData2().viewFrustum;
			a_out.tl = fr.fLeft;
			a_out.tr = fr.fRight;
			a_out.tb = fr.fBottom;
			a_out.tt = fr.fTop;
			a_out.nearD = fr.fNear;
			a_out.farD = fr.fFar;
			return true;
		}

		// Screen rectangle (view-space tangents) the ball covers, widened by what the lens looks beyond its outline
		// (the shader tilts a rim ray outward by a tangent of up to 0.45 * bend). False when the camera is inside
		// the ball or the ball is off screen. The ball has no facing: the rectangle is the same from every side.
		bool PortalRect(const Portal& a_p, const CamInfo& a_cam, float& a_l, float& a_r, float& a_b, float& a_t)
		{
			const Vec3 d = a_p.c - a_cam.pos;
			if (portal::Length(d) < a_p.radius * 1.1f) {
				return false;  // inside the ball: it is on top of the camera
			}
			const float lens = std::atan(0.45f * Settings::Get().seeThroughBend);
			float       l, r, b, t;
			if (!portal::SphereTangentRect({ portal::Dot(d, a_cam.right), portal::Dot(d, a_cam.up), portal::Dot(d, a_cam.fwd) }, a_p.radius, lens, l, r, b, t)) {
				return false;
			}
			l = (std::max)(l, a_cam.tl);
			r = (std::min)(r, a_cam.tr);
			b = (std::max)(b, a_cam.tb);
			t = (std::min)(t, a_cam.tt);
			if (l >= r || b >= t) {
				return false;
			}
			a_l = l;
			a_r = r;
			a_b = b;
			a_t = t;
			return true;
		}

		bool Invert4(const float* m, float* inv)
		{
			double a[4][8];
			for (int r = 0; r < 4; ++r) {
				for (int c = 0; c < 4; ++c) {
					a[r][c] = m[r * 4 + c];
					a[r][4 + c] = (r == c) ? 1.0 : 0.0;
				}
			}
			for (int i = 0; i < 4; ++i) {
				int piv = i;
				for (int k = i + 1; k < 4; ++k) {
					if (std::fabs(a[k][i]) > std::fabs(a[piv][i])) {
						piv = k;
					}
				}
				if (std::fabs(a[piv][i]) < 1e-12) {
					return false;
				}
				for (int c = 0; c < 8; ++c) {
					std::swap(a[i][c], a[piv][c]);
				}
				const double d = a[i][i];
				for (int c = 0; c < 8; ++c) {
					a[i][c] /= d;
				}
				for (int k = 0; k < 4; ++k) {
					if (k == i) {
						continue;
					}
					const double f = a[k][i];
					for (int c = 0; c < 8; ++c) {
						a[k][c] -= f * a[i][c];
					}
				}
			}
			for (int r = 0; r < 4; ++r) {
				for (int c = 0; c < 4; ++c) {
					inv[r * 4 + c] = static_cast<float>(a[r][4 + c]);
				}
			}
			return true;
		}

		void Mul4(const float* a, const float* b, float* out)  // row-vector convention: out = a * b
		{
			for (int r = 0; r < 4; ++r) {
				for (int c = 0; c < 4; ++c) {
					out[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] + a[r * 4 + 2] * b[2 * 4 + c] + a[r * 4 + 3] * b[3 * 4 + c];
				}
			}
		}

		// ---- hooks ----
		// Another mod's hook we can safely hook on top of: an E9 jump over the first instruction(s), maybe padded
		// with CC/90 to the end of the instruction it cut, then the rest of our expected bytes unchanged (the right
		// function, only its start replaced), and the jump ends in a DLL. Community Shaders' patch on 1.5.97 is exactly
		// this: E9 rel32 CC CC, then bytes 7..15 as expected. MinHook copies that jump into our trampoline as an
		// absolute one, so the call order becomes ours -> the other mod -> the game. Returns the owner, or empty.
		std::string ChainedOwner(std::uintptr_t a_addr, const std::array<std::uint8_t, 16>& a_want)
		{
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(a_addr);
			if (bytes[0] != 0xE9) {
				return {};
			}
			std::size_t k = 5;
			while (k < 8 && bytes[k] != a_want[k] && (bytes[k] == 0xCC || bytes[k] == 0x90)) {
				++k;
			}
			if (std::memcmp(bytes + k, a_want.data() + k, a_want.size() - k) != 0) {
				return {};
			}
			return HookOwner::JumpOwner(a_addr);
		}

		// TEST ONLY (2026-12-10): SimulateForeignBuildHook = true in PortalSpheres_Test.ini plants, before our check,
		// a hook on BuildCameraStateData shaped like Community Shaders' on 1.5.97 (E9 to a relay page near the game,
		// CC CC, the relay jumping into a "foreign" detour in this DLL that counts and calls the original), so the
		// chaining can be tested on 1.7.104 without installing Community Shaders.
		using BuildFn = void (*)(void*, void*, const void*, bool, std::uint64_t);
		BuildFn                    g_simOrig = nullptr;
		std::atomic<std::uint64_t> g_simCalls{ 0 }, g_simInsideOurs{ 0 }, g_ourBuildCalls{ 0 };
		bool                       g_simActive = false;
		thread_local bool          t_inOurBuild = false;

		void Sim_ForeignBuild(void* a_state, void* a_entry, const void* a_cam, bool a_jitter, std::uint64_t a5)
		{
			++g_simCalls;
			if (t_inOurBuild) {
				++g_simInsideOurs;
			}
			g_simOrig(a_state, a_entry, a_cam, a_jitter, a5);
		}

		void SimulateForeignHook(std::uintptr_t a_addr, const std::array<std::uint8_t, 16>& a_want)
		{
			// Only over the untouched function, and only where its first two instructions are 3 + 4 bytes.
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(a_addr);
			if (std::memcmp(bytes, a_want.data(), a_want.size()) != 0 || bytes[0] != 0x48 || bytes[1] != 0x8B || bytes[2] != 0xC4) {
				logger::warn("[view] TEST: SimulateForeignBuildHook: the function is not untouched; nothing planted");
				return;
			}
			// A page within +-2 GB of the function (below the game's image), like a hook library's relay page.
			std::uint8_t* page = nullptr;
			const auto    base = REL::Module::get().base() & ~std::uintptr_t{ 0xFFFF };
			for (std::uintptr_t at = base - 0x10000; at > base - 0x70000000 && !page; at -= 0x10000) {
				page = static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(at), 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
			}
			if (!page) {
				logger::warn("[view] TEST: SimulateForeignBuildHook: no page near the game; nothing planted");
				return;
			}
			auto absJump = [](std::uint8_t* a_at, std::uintptr_t a_to) {  // FF 25 00000000 <imm64>
				a_at[0] = 0xFF;
				a_at[1] = 0x25;
				std::memset(a_at + 2, 0, 4);
				std::memcpy(a_at + 6, &a_to, 8);
			};
			// relay: jump into the foreign detour
			absJump(page, reinterpret_cast<std::uintptr_t>(&Sim_ForeignBuild));
			// the foreign mod's trampoline: the two instructions its jump replaced, then back to the third
			std::uint8_t* tramp = page + 0x40;
			std::memcpy(tramp, bytes, 7);
			absJump(tramp + 7, a_addr + 7);
			g_simOrig = reinterpret_cast<BuildFn>(tramp);
			FlushInstructionCache(GetCurrentProcess(), page, 0x1000);
			// the patch itself: E9 rel32 CC CC over the first 7 bytes
			std::uint8_t patch[7]{ 0xE9, 0, 0, 0, 0, 0xCC, 0xCC };
			const auto   rel = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(page) - static_cast<std::intptr_t>(a_addr + 5));
			std::memcpy(patch + 1, &rel, 4);
			DWORD old{};
			VirtualProtect(reinterpret_cast<void*>(a_addr), sizeof(patch), PAGE_EXECUTE_READWRITE, &old);
			std::memcpy(reinterpret_cast<void*>(a_addr), patch, sizeof(patch));
			VirtualProtect(reinterpret_cast<void*>(a_addr), sizeof(patch), old, &old);
			FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(a_addr), sizeof(patch));
			g_simActive = true;
			logger::warn("[view] TEST: SimulateForeignBuildHook: planted a foreign-style hook at {:#x} (relay {:#x})", a_addr, reinterpret_cast<std::uintptr_t>(page));
		}

		void LogSimulation()
		{
			if (g_simActive) {
				logger::info("[view] TEST: simulated foreign hook ran {} times ({} of them called from inside ours); our build hook ran {} times",
					g_simCalls.load(), g_simInsideOurs.load(), g_ourBuildCalls.load());
			}
		}

		// The address to hook, or 0 (logged) when the function can't be hooked: no id for this game version, or
		// not the first bytes we expect (usually another mod patched it first; HookOwner names that mod).
		std::uintptr_t CheckHook(const HookSpec& a_spec)
		{
			const auto id = Id(a_spec.id);
			if (id == 0) {
				logger::error("[view] {} (AE id {}): no id for this game version -- not hooked", a_spec.name, a_spec.id);
				return 0;
			}
			const bool  seOwn = !REL::Module::IsAE() && std::any_of(a_spec.sePrologue.begin(), a_spec.sePrologue.end(), [](auto b) { return b != 0; });
			const auto& want = seOwn ? a_spec.sePrologue : a_spec.prologue;
			const auto  addr = REL::ID(id).address();
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(addr);
			if (std::memcmp(bytes, want.data(), want.size()) != 0) {
				if (a_spec.chainable) {
					if (const auto owner = ChainedOwner(addr, want); !owner.empty()) {
						logger::info("[view] {} (id {}) at {:#x}: already hooked by {} -- hooking after it (chained)", a_spec.name, id, addr, owner);
						return addr;
					}
				}
				std::string got;
				for (std::size_t i = 0; i < want.size(); ++i) {
					got += std::format("{:02X} ", bytes[i]);
				}
				logger::error("[view] {} (id {}) at {:#x}: unexpected first bytes {}-- not hooked", a_spec.name, id, addr, got);
				logger::error("[view] {}: already patched by another mod? found {}", a_spec.name, HookOwner::Describe(addr));
				return 0;
			}
			return addr;
		}

		std::vector<std::uintptr_t> g_applied;  // our hooks in place (taken out again if the set can't be completed)

		// See-through failed to start or switched itself off (not SeeThrough = false: the player chose that).
		// Players only saw plain balls and reported "not see-through" with no log (2026-12-10), so say it once.
		std::atomic<bool> g_startFailed{ false };
		std::atomic<bool> g_gameLoaded{ false };
		std::atomic<bool> g_told{ false };

		void TellPlayer()
		{
			if (!g_startFailed || !g_gameLoaded || g_told.exchange(true)) {
				return;
			}
			SKSE::GetTaskInterface()->AddTask([]() {
				// A message box, not a HUD notification: the notification was too small to read (user, 2026-12-10).
				RE::DebugMessageBox(
					"Portal Spheres: see-through portals are off this session.\n\n"
					"Portals still work; you just can't see through them. Usually another mod changed the same part of the "
					"game first. PortalSpheres.log (My Games/Skyrim Special Edition/SKSE) names it: please include that file "
					"in a bug report.");
				logger::info("[view] told the player in a message box that see-through portals are off");
			});
		}

		void Failed()
		{
			g_startFailed = true;
			TellPlayer();
		}

		bool ApplyHook(const HookSpec& a_spec, std::uintptr_t a_addr, void* a_detour, void** a_original)
		{
			const auto addr = a_addr;
			const auto id = Id(a_spec.id);
			if (const auto st = MH_CreateHook(reinterpret_cast<void*>(addr), a_detour, a_original); st != MH_OK) {
				logger::error("[view] {}: MH_CreateHook failed: {}", a_spec.name, MH_StatusToString(st));
				return false;
			}
			if (const auto st = MH_EnableHook(reinterpret_cast<void*>(addr)); st != MH_OK) {
				logger::error("[view] {}: MH_EnableHook failed: {}", a_spec.name, MH_StatusToString(st));
				return false;
			}
			g_applied.push_back(addr);
			logger::info("[view] hooked {} (id {}) at {:#x}", a_spec.name, id, addr);
			// Self-check of the owner finder on a patch we know: our own hook must read as PortalSpheres.dll.
			logger::info("[view] owner check on our own hook (must name PortalSpheres.dll): {}", HookOwner::Describe(addr));
			return true;
		}

		ID3D11Device* Device() { return reinterpret_cast<ID3D11Device*>(RE::BSGraphics::Renderer::GetDevice()); }

		void* SceneNode()
		{
			return *reinterpret_cast<void**>(REL::ID(Id(kIdSceneNode)).address());
		}

		// The engine's own state words, which it sets around a submit.
		void PokeBeforeBind()
		{
			auto* dirty = reinterpret_cast<std::uint32_t*>(REL::ID(Id(kIdShadowState)).address());
			auto* s88 = reinterpret_cast<std::uint32_t*>(REL::ID(Id(kIdState88)).address());
			auto* s8c = reinterpret_cast<std::uint32_t*>(REL::ID(Id(kIdState8c)).address());
			if (*s88 != 3) {
				*s88 = 3;
				if (*s8c == 3) {
					*dirty &= ~4u;
				} else {
					*dirty |= 4u;
				}
			}
		}

		void PokeBeforeSubmit(std::uint32_t a_value)
		{
			auto* dirty = reinterpret_cast<std::uint32_t*>(REL::ID(Id(kIdShadowState)).address());
			auto* s9c = reinterpret_cast<std::uint32_t*>(REL::ID(Id(kIdState9c)).address());
			if (*s9c != a_value) {
				*s9c = a_value;
				*dirty |= 0x20u;
			}
		}

		void SetAccFields(std::uint8_t* a_acc, const Vec3& a_pos)
		{
			*reinterpret_cast<std::uint8_t*>(a_acc + 0xB8) = 1;
			*reinterpret_cast<std::uint8_t*>(a_acc + 0x178) = 1;
			*reinterpret_cast<void**>(a_acc + 0x148) = SceneNode();
			*reinterpret_cast<std::uint32_t*>(a_acc + 0x150) = 0;  // render mode: normal
			*reinterpret_cast<float*>(a_acc + 0x16C) = a_pos.x;
			*reinterpret_cast<float*>(a_acc + 0x170) = a_pos.y;
			*reinterpret_cast<float*>(a_acc + 0x174) = a_pos.z;
		}

		bool EnsureTextures(ID3D11Texture2D* a_mainTex)
		{
			D3D11_TEXTURE2D_DESC d{};
			a_mainTex->GetDesc(&d);
			if (g_tex[0] && g_w == d.Width && g_h == d.Height && g_fmt == d.Format) {
				return true;
			}
			g_w = d.Width;
			g_h = d.Height;
			g_fmt = d.Format;
			d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			d.MiscFlags = 0;
			d.MipLevels = 1;
			d.ArraySize = 1;
			d.SampleDesc.Count = 1;
			d.SampleDesc.Quality = 0;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.CPUAccessFlags = 0;
			for (int i = 0; i < 2; ++i) {
				g_tex[i].Reset();
				g_srv[i].Reset();
				if (FAILED(Device()->CreateTexture2D(&d, nullptr, &g_tex[i])) || FAILED(Device()->CreateShaderResourceView(g_tex[i].Get(), nullptr, &g_srv[i]))) {
					logger::error("[view] cannot create the view texture {} ({}x{} format {})", i, d.Width, d.Height, static_cast<int>(d.Format));
					return false;
				}
			}
			g_prevTex.Reset();
			g_prevSrv.Reset();
			g_prevValid = false;
			if (FAILED(Device()->CreateTexture2D(&d, nullptr, &g_prevTex)) || FAILED(Device()->CreateShaderResourceView(g_prevTex.Get(), nullptr, &g_prevSrv))) {
				logger::warn("[view] cannot create the previous-frame texture: the tunnel effect is off");
				g_prevTex.Reset();
				g_prevSrv.Reset();
			}
			logger::info("[view] view textures {}x{} format {}", d.Width, d.Height, static_cast<int>(d.Format));
			return true;
		}

		// ---- the oblique near plane ----
		// The virtual camera sits behind the exit sphere's plane, with the wall the sphere hangs on between
		// it and the picture. Replacing the depth column of the camera's matrices with that plane clips
		// everything on the camera's side of it (Lengyel's oblique near-plane clipping, D3D depth 0..1).
		struct Oblique
		{
			bool  active{ false };
			Vec3  n;       // plane normal, toward the kept side
			float dRel{ 0.0f };  // n . (camera - point on plane) + bias
			Vec3  fwd, up, right;
			float tl{ 0 }, tr{ 0 }, tb{ 0 }, tt{ 0 }, nearD{ 0 }, farD{ 0 };
		};
		Oblique g_obl;

		void PatchEntry(std::uint8_t* a_entry)
		{
			float* P = reinterpret_cast<float*>(a_entry + 0x80);
			float* VP = reinterpret_cast<float*>(a_entry + 0xC0);
			float* VPu = reinterpret_cast<float*>(a_entry + 0x140);
			float* Pu = reinterpret_cast<float*>(a_entry + 0x1C0);
			float* V = reinterpret_cast<float*>(a_entry + 0x40);
			const Oblique& o = g_obl;

			// the far corner of the frustum where the plane is most on the kept side
			float bestVal = -1e30f;
			for (const float tx : { o.tl, o.tr }) {
				for (const float ty : { o.tb, o.tt }) {
					const Vec3 q = o.fwd * o.farD + o.right * (o.farD * tx) + o.up * (o.farD * ty);
					bestVal = (std::max)(bestVal, portal::Dot(o.n, q) + o.dRel);
				}
			}
			if (bestVal <= 1e-3f) {
				return;  // the plane faces away from the whole frustum
			}
			const float k = o.farD / bestVal;
			float       VPn[16];
			std::memcpy(VPn, VP, sizeof(VPn));
			VPn[0 * 4 + 2] = k * o.n.x;
			VPn[1 * 4 + 2] = k * o.n.y;
			VPn[2 * 4 + 2] = k * o.n.z;
			VPn[3 * 4 + 2] = k * o.dRel;
			float Vi[16], Pn[16];
			if (!Invert4(V, Vi)) {
				return;
			}
			Mul4(Vi, VPn, Pn);  // VP = V * P  ->  P = V^-1 * VP
			for (int r = 0; r < 4; ++r) {
				VP[r * 4 + 2] = VPn[r * 4 + 2];
				VPu[r * 4 + 2] = VPn[r * 4 + 2];
				P[r * 4 + 2] = Pn[r * 4 + 2];
				Pu[r * 4 + 2] = Pn[r * 4 + 2];
			}
		}

		// ---- draw trace (debug) ----
		// With the cull tests on, the frame in which Print Screen is pressed writes every draw call made inside the
		// engine's water stage to PortalSpheres_dumps/NNN_trace_<pass_blue|pass_orange|real>.txt: targets, depth, stencil and
		// blend state, the textures bound to the pixel shader, and the shader constants. To compare a water draw in a
		// picture with the same draw in the real view.
		bool          g_traceFrame{ false };  // set once a frame (DumpBeginFrame)
		int           g_traceSerial{ 0 };
		const char*   g_traceLabel{ "real" };
		std::ofstream g_trace;
		int           g_traceDraws{ 0 };
		using DrawIndexed_t = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);
		using DrawIndexedInstanced_t = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
		using Draw_t = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT);
		DrawIndexed_t          g_origDrawIndexed{ nullptr };
		DrawIndexedInstanced_t g_origDrawIndexedInstanced{ nullptr };
		Draw_t                 g_origDraw{ nullptr };

		std::string TraceName(ID3D11Resource* a_res)
		{
			if (!a_res) {
				return "-";
			}
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			auto& dsd = RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData();
			for (int i = 0; i < RE::RENDER_TARGETS::kTOTAL; ++i) {
				if (reinterpret_cast<ID3D11Resource*>(rd->renderTargets[i].texture) == a_res) {
					return std::format("rt{}", i);
				}
				if (reinterpret_cast<ID3D11Resource*>(rd->renderTargets[i].textureCopy) == a_res) {
					return std::format("rt{}copy", i);
				}
			}
			for (int i = 0; i < RE::RENDER_TARGETS_DEPTHSTENCIL::kTOTAL; ++i) {
				if (reinterpret_cast<ID3D11Resource*>(dsd.depthStencils[i].texture) == a_res) {
					return std::format("ds{}", i);
				}
			}
			D3D11_RESOURCE_DIMENSION dim{};
			a_res->GetType(&dim);
			if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
				D3D11_TEXTURE2D_DESC d{};
				static_cast<ID3D11Texture2D*>(a_res)->GetDesc(&d);
				return std::format("tex({}x{} fmt{} array{} mips{})", d.Width, d.Height, static_cast<int>(d.Format), d.ArraySize, d.MipLevels);
			}
			return std::format("res(dim {})", static_cast<int>(dim));
		}

		void TraceBuffer(ID3D11DeviceContext* a_ctx, const char* a_what, UINT a_slot, ID3D11Buffer* a_buf)
		{
			if (!a_buf) {
				return;
			}
			D3D11_BUFFER_DESC d{};
			a_buf->GetDesc(&d);
			D3D11_BUFFER_DESC sd{};
			sd.ByteWidth = d.ByteWidth;
			sd.Usage = D3D11_USAGE_STAGING;
			sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			ComPtr<ID3D11Buffer> staging;
			if (FAILED(Device()->CreateBuffer(&sd, nullptr, &staging))) {
				return;
			}
			a_ctx->CopyResource(staging.Get(), a_buf);
			D3D11_MAPPED_SUBRESOURCE map{};
			if (FAILED(a_ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) {
				return;
			}
			const auto* f = static_cast<const float*>(map.pData);
			const UINT  n = (std::min)(d.ByteWidth / 4, 192u);
			g_trace << "  " << a_what << a_slot << " (" << d.ByteWidth << " bytes):";
			for (UINT i = 0; i < n; ++i) {
				if (i % 4 == 0) {
					g_trace << "\n    [" << i / 4 << "]";
				}
				g_trace << " " << std::format("{:.6g}", f[i]);
			}
			g_trace << "\n";
			a_ctx->Unmap(staging.Get(), 0);
		}

		// TEST (2026-11-30 night, docs/CULL-BUG.md "FOURTH SIGHTING"): every draw of a whole picture. With the cull tests on,
		// each picture's two submits (depth pre-pass, colour) are counted every frame (shown in the [view-debug] line), and
		// in a capture frame every draw gets one line in NNN_draws_<pass>.txt. The cull keeps the nearby world in a bad
		// picture; this shows whether its draws are missing, or made and wrong (target, depth state, shaders).
		int           g_patchDepth{ 0 };
		int           g_drawCount{ 0 };
		int           g_passDraws[2][2]{ { -1, -1 }, { -1, -1 } };  // per ball: pre-pass, colour (-1: not run)
		std::ofstream g_allTrace;

		void CountDraw(ID3D11DeviceContext* a_ctx, const char* a_kind, UINT a_count)
		{
			const int n = g_drawCount++;
			if (!g_allTrace.is_open()) {
				return;
			}
			ID3D11RenderTargetView* rtv[4]{};
			ID3D11DepthStencilView* dsv = nullptr;
			a_ctx->OMGetRenderTargets(4, rtv, &dsv);
			std::string line = std::format("d{} {} {} rt", n, a_kind, a_count);
			for (auto* v : rtv) {
				ComPtr<ID3D11Resource> res;
				if (v) {
					v->GetResource(&res);
					v->Release();
				}
				line += " " + TraceName(res.Get());
			}
			{
				ComPtr<ID3D11Resource> res;
				if (dsv) {
					dsv->GetResource(&res);
					dsv->Release();
				}
				line += " ds " + TraceName(res.Get());
			}
			ComPtr<ID3D11DepthStencilState> ds;
			UINT                            ref = 0;
			a_ctx->OMGetDepthStencilState(&ds, &ref);
			if (ds) {
				D3D11_DEPTH_STENCIL_DESC d{};
				ds->GetDesc(&d);
				line += std::format(" z{}{}f{} st{}f{}r{}", d.DepthEnable, static_cast<int>(d.DepthWriteMask), static_cast<int>(d.DepthFunc), d.StencilEnable, static_cast<int>(d.FrontFace.StencilFunc), ref);
			}
			ComPtr<ID3D11BlendState> bs;
			FLOAT                    bf[4]{};
			UINT                     mask = 0;
			a_ctx->OMGetBlendState(&bs, bf, &mask);
			if (bs) {
				D3D11_BLEND_DESC d{};
				bs->GetDesc(&d);
				line += std::format(" wm{:x} bl{}", d.RenderTarget[0].RenderTargetWriteMask, d.RenderTarget[0].BlendEnable);
			}
			ComPtr<ID3D11RasterizerState> rs;
			a_ctx->RSGetState(&rs);
			if (rs) {
				D3D11_RASTERIZER_DESC d{};
				rs->GetDesc(&d);
				line += std::format(" cull{}", static_cast<int>(d.CullMode));
			}
			ComPtr<ID3D11PixelShader>  ps;
			ComPtr<ID3D11VertexShader> vs;
			a_ctx->PSGetShader(&ps, nullptr, nullptr);
			a_ctx->VSGetShader(&vs, nullptr, nullptr);
			line += std::format(" vs {} ps {}\n", static_cast<void*>(vs.Get()), static_cast<void*>(ps.Get()));
			g_allTrace << line;
		}

		void TraceDraw(ID3D11DeviceContext* a_ctx, const char* a_kind, UINT a_count)
		{
			CountDraw(a_ctx, a_kind, a_count);
			if (!g_trace.is_open() || g_traceDraws >= 400) {
				return;
			}
			g_trace << "draw " << g_traceDraws++ << ": " << a_kind << " count " << a_count << "\n";
			ID3D11RenderTargetView* rtv[4]{};
			ID3D11DepthStencilView* dsv = nullptr;
			a_ctx->OMGetRenderTargets(4, rtv, &dsv);
			g_trace << "  targets:";
			for (auto* v : rtv) {
				ComPtr<ID3D11Resource> res;
				if (v) {
					v->GetResource(&res);
					v->Release();
				}
				g_trace << " " << TraceName(res.Get());
			}
			{
				ComPtr<ID3D11Resource> res;
				if (dsv) {
					dsv->GetResource(&res);
					dsv->Release();
				}
				g_trace << "; depth " << TraceName(res.Get()) << "\n";
			}
			{
				ComPtr<ID3D11DepthStencilState> st;
				UINT                            ref = 0;
				a_ctx->OMGetDepthStencilState(&st, &ref);
				if (st) {
					D3D11_DEPTH_STENCIL_DESC d{};
					st->GetDesc(&d);
					g_trace << std::format("  depth: enable {} write {} func {}; stencil: enable {} ref {} read {:#x} write {:#x} front(func {} pass {} fail {} zfail {})\n", d.DepthEnable,
						static_cast<int>(d.DepthWriteMask), static_cast<int>(d.DepthFunc), d.StencilEnable, ref, d.StencilReadMask, d.StencilWriteMask, static_cast<int>(d.FrontFace.StencilFunc),
						static_cast<int>(d.FrontFace.StencilPassOp), static_cast<int>(d.FrontFace.StencilFailOp), static_cast<int>(d.FrontFace.StencilDepthFailOp));
				}
			}
			{
				ComPtr<ID3D11BlendState> st;
				FLOAT                    bf[4]{};
				UINT                     mask = 0;
				a_ctx->OMGetBlendState(&st, bf, &mask);
				if (st) {
					D3D11_BLEND_DESC d{};
					st->GetDesc(&d);
					for (int i = 0; i < (d.IndependentBlendEnable ? 3 : 1); ++i) {
						const auto& t = d.RenderTarget[i];
						g_trace << std::format("  blend[{}]: enable {} src {} dst {} op {} srcA {} dstA {} opA {} writemask {:#x}\n", i, t.BlendEnable, static_cast<int>(t.SrcBlend), static_cast<int>(t.DestBlend),
							static_cast<int>(t.BlendOp), static_cast<int>(t.SrcBlendAlpha), static_cast<int>(t.DestBlendAlpha), static_cast<int>(t.BlendOpAlpha), t.RenderTargetWriteMask);
					}
					g_trace << std::format("  blend: alphaToCoverage {} factor {:.3g} {:.3g} {:.3g} {:.3g} samplemask {:#x}\n", d.AlphaToCoverageEnable, bf[0], bf[1], bf[2], bf[3], mask);
				}
			}
			{
				ComPtr<ID3D11RasterizerState> st;
				a_ctx->RSGetState(&st);
				D3D11_VIEWPORT vp{};
				UINT           n = 1;
				a_ctx->RSGetViewports(&n, &vp);
				D3D11_RASTERIZER_DESC d{};
				if (st) {
					st->GetDesc(&d);
				}
				g_trace << std::format("  raster: cull {} depthbias {} scissor {} depthclip {}; viewport {:.0f},{:.0f} {:.0f}x{:.0f} z {:.3g}..{:.3g}\n", static_cast<int>(d.CullMode), d.DepthBias, d.ScissorEnable,
					d.DepthClipEnable, vp.TopLeftX, vp.TopLeftY, vp.Width, vp.Height, vp.MinDepth, vp.MaxDepth);
			}
			{
				ComPtr<ID3D11PixelShader>  ps;
				ComPtr<ID3D11VertexShader> vs;
				a_ctx->PSGetShader(&ps, nullptr, nullptr);
				a_ctx->VSGetShader(&vs, nullptr, nullptr);
				g_trace << "  shaders: vs " << static_cast<void*>(vs.Get()) << " ps " << static_cast<void*>(ps.Get()) << "\n  ps textures:";
				ID3D11ShaderResourceView* srv[16]{};
				a_ctx->PSGetShaderResources(0, 16, srv);
				for (int i = 0; i < 16; ++i) {
					if (srv[i]) {
						ComPtr<ID3D11Resource> res;
						srv[i]->GetResource(&res);
						srv[i]->Release();
						g_trace << " " << i << "=" << TraceName(res.Get());
					}
				}
				g_trace << "\n";
			}
			for (const UINT slot : { 0u, 1u, 2u, 12u }) {
				ID3D11Buffer* b = nullptr;
				a_ctx->PSGetConstantBuffers(slot, 1, &b);
				TraceBuffer(a_ctx, "ps cb", slot, b);
				if (b) {
					b->Release();
				}
				b = nullptr;
				a_ctx->VSGetConstantBuffers(slot, 1, &b);
				TraceBuffer(a_ctx, "vs cb", slot, b);
				if (b) {
					b->Release();
				}
			}
		}

		void STDMETHODCALLTYPE Trace_DrawIndexed(ID3D11DeviceContext* a_ctx, UINT a_count, UINT a_start, INT a_base)
		{
			TraceDraw(a_ctx, "indexed", a_count);
			g_origDrawIndexed(a_ctx, a_count, a_start, a_base);
		}

		void STDMETHODCALLTYPE Trace_DrawIndexedInstanced(ID3D11DeviceContext* a_ctx, UINT a_count, UINT a_instances, UINT a_start, INT a_base, UINT a_startInstance)
		{
			TraceDraw(a_ctx, "indexed instanced", a_count);
			g_origDrawIndexedInstanced(a_ctx, a_count, a_instances, a_start, a_base, a_startInstance);
		}

		void STDMETHODCALLTYPE Trace_Draw(ID3D11DeviceContext* a_ctx, UINT a_count, UINT a_start)
		{
			TraceDraw(a_ctx, "plain", a_count);
			g_origDraw(a_ctx, a_count, a_start);
		}

		// swaps the three draw entries of the context's method table (a_on: to the tracers; else back)
		void TracePatch(ID3D11DeviceContext* a_ctx, bool a_on)
		{
			// nested: the whole-picture count wraps the water stage's detailed trace
			if (a_on) {
				if (g_patchDepth++ > 0) {
					return;
				}
			} else {
				if (g_patchDepth == 0 || --g_patchDepth > 0) {
					return;
				}
			}
			auto** vt = *reinterpret_cast<void***>(a_ctx);
			DWORD  old = 0;
			if (!VirtualProtect(vt + 12, sizeof(void*) * 9, PAGE_READWRITE, &old)) {
				g_patchDepth = 0;
				return;
			}
			if (a_on) {
				g_origDrawIndexed = reinterpret_cast<DrawIndexed_t>(vt[12]);
				g_origDraw = reinterpret_cast<Draw_t>(vt[13]);
				g_origDrawIndexedInstanced = reinterpret_cast<DrawIndexedInstanced_t>(vt[20]);
				vt[12] = reinterpret_cast<void*>(&Trace_DrawIndexed);
				vt[13] = reinterpret_cast<void*>(&Trace_Draw);
				vt[20] = reinterpret_cast<void*>(&Trace_DrawIndexedInstanced);
			} else if (g_origDrawIndexed) {
				vt[12] = reinterpret_cast<void*>(g_origDrawIndexed);
				vt[13] = reinterpret_cast<void*>(g_origDraw);
				vt[20] = reinterpret_cast<void*>(g_origDrawIndexedInstanced);
				g_origDrawIndexed = nullptr;
			}
			VirtualProtect(vt + 12, sizeof(void*) * 9, old, &old);
		}

		// after an exception inside a pass: the draw entries back to the originals, whatever the nesting
		void TraceUnpatchAll()
		{
			if (g_patchDepth > 0) {
				g_patchDepth = 1;
				ComPtr<ID3D11DeviceContext> ctx;
				Device()->GetImmediateContext(&ctx);
				TracePatch(ctx.Get(), false);
			}
			if (g_allTrace.is_open()) {
				g_allTrace.close();
			}
		}

		// the engine's water stage, with every draw in it written down
		void TracedWaterStage(void* a_acc, std::uint32_t a_flags)
		{
			ComPtr<ID3D11DeviceContext> ctx;
			Device()->GetImmediateContext(&ctx);
			const auto path = g_dumpDir + std::format("{:03}_trace_{}.txt", g_traceSerial, g_traceLabel);
			// one file per capture: the first stage of a capture starts the file over, later ones (the real frame has
			// several) are added to it
			static std::unordered_map<std::string, int> opened;
			const bool fresh = opened[g_traceLabel] != g_traceSerial;
			opened[g_traceLabel] = g_traceSerial;
			g_trace.open(path, fresh ? std::ios::trunc : std::ios::app);
			g_trace << "==== water stage, " << g_traceLabel << ", flags " << std::format("{:#x}", a_flags) << ", accumulator render mode "
					<< *reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(a_acc) + 0x150) << ", secondary-view switch "
					<< static_cast<int>(*reinterpret_cast<std::uint8_t*>(REL::ID(Id(kIdSecondaryView)).address())) << " ====\n";
			g_traceDraws = 0;
			if (g_allTrace.is_open()) {
				g_allTrace << "---- water stage starts ----\n";
			}
			TracePatch(ctx.Get(), true);
			g_origWaterStage(a_acc, a_flags);
			TracePatch(ctx.Get(), false);
			if (g_allTrace.is_open()) {
				g_allTrace << "---- water stage ends ----\n";
			}
			g_trace << "==== end: " << g_traceDraws << " draws ====\n";
			g_trace.close();
			logger::info("[view-dump] wrote {} ({} draws)", path, g_traceDraws);
		}

		void Hook_WaterStage(void* a_acc, std::uint32_t a_flags)
		{
			// In a pass: make the accumulator's camera (accumulator + 0x10, the picture's) current and upload the
			// per-frame constants, before the water is drawn. An upload alone is not enough: the constants would still
			// carry the real camera's position. The stage itself makes these same two calls, but only AFTER the water.
			if (g_frameOpenHeld) {
				if (auto* cam = *reinterpret_cast<void**>(static_cast<std::uint8_t*>(a_acc) + 0x10)) {
					reinterpret_cast<SetCameraData_t>(REL::ID(Id(kIdSetCameraData)).address())(reinterpret_cast<void*>(REL::ID(Id(kIdCameraState)).address()), cam, a_flags);
				}
				reinterpret_cast<UploadFrameConstants_t>(REL::ID(Id(kIdUploadFrameConstants)).address())(reinterpret_cast<void*>(REL::ID(Id(kIdRenderer)).address()), a_flags);
			}
			if (g_stage.active) {
				auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
				auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
				if (rd && renderer) {
					auto same = [](ID3D11Texture2D* x, ID3D11Texture2D* y) {
						D3D11_TEXTURE2D_DESC dx{}, dy{};
						x->GetDesc(&dx);
						y->GetDesc(&dy);
						return dx.Width == dy.Width && dx.Height == dy.Height && dx.Format == dy.Format && dx.SampleDesc.Count == dy.SampleDesc.Count;
					};
					ComPtr<ID3D11DeviceContext> d3d;
					Device()->GetImmediateContext(&d3d);
					auto& dsd = renderer->GetDepthStencilData();
					auto* col = reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[RE::RENDER_TARGETS::kMAIN].texture);
					auto* colCopy = reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[RE::RENDER_TARGETS::kMAIN_COPY].texture);
					auto* depth = reinterpret_cast<ID3D11Texture2D*>(dsd.depthStencils[RE::RENDER_TARGETS_DEPTHSTENCIL::kMAIN].texture);
					if (col && colCopy && same(col, colCopy)) {
						const auto&     b = g_stage.box;
						const D3D11_BOX src{ static_cast<UINT>(b.left), static_cast<UINT>(b.top), 0, static_cast<UINT>(b.right), static_cast<UINT>(b.bottom), 1 };
						d3d->CopySubresourceRegion(colCopy, 0, src.left, src.top, 0, col, 0, &src);
						g_stage.done |= 1;
					}
					for (const auto slot : { RE::RENDER_TARGETS_DEPTHSTENCIL::kMAIN_COPY, RE::RENDER_TARGETS_DEPTHSTENCIL::kPOST_ZPREPASS_COPY }) {
						auto* copy = reinterpret_cast<ID3D11Texture2D*>(dsd.depthStencils[slot].texture);
						// What water measures its depth against (kPOST_ZPREPASS_COPY) must be the depth from BEFORE the
						// solid stage: by now the main depth buffer has the water's own surface in it (capture of 22:04:
						// over the water it is an exact plane, stencil 4), and water that reads its own surface as "the
						// ground behind it" is zero deep and fully clear. The pass takes that copy after its pre-pass.
						if (slot == RE::RENDER_TARGETS_DEPTHSTENCIL::kPOST_ZPREPASS_COPY && g_stage.waterDepthTaken) {
							continue;
						}
						if (depth && copy && same(depth, copy)) {
							d3d->CopyResource(copy, depth);
							g_stage.done |= slot == RE::RENDER_TARGETS_DEPTHSTENCIL::kMAIN_COPY ? 2 : 4;
						}
					}
				}
				g_stage.active = false;  // once per submit
			}
			if (g_traceFrame) {
				TracedWaterStage(a_acc, a_flags);
			} else {
				g_origWaterStage(a_acc, a_flags);
			}
		}

		void Hook_Build(void* a_state, void* a_entry, const void* a_cam, bool a_jitter, std::uint64_t a5)
		{
			if (g_simActive) {  // test only (SimulateForeignBuildHook)
				++g_ourBuildCalls;
				t_inOurBuild = true;
				g_origBuild(a_state, a_entry, a_cam, a_jitter, a5);
				t_inOurBuild = false;
			} else {
				g_origBuild(a_state, a_entry, a_cam, a_jitter, a5);
			}
			if (g_obl.active && g_cam && a_cam == static_cast<const void*>(g_cam)) {
				PatchEntry(static_cast<std::uint8_t*>(a_entry));
			}
		}

		// ---- what a pass moves and puts back ----
		// The sky (dome, clouds, sun, moons) is centred on the real camera; for a pass its nodes are shifted by
		// (virtual camera - real camera) so the sky surrounds the virtual camera. Their bounds get a huge radius
		// while the cull runs, so the custom cull planes can never reject a cloud layer.
		struct SkySaved
		{
			RE::NiAVObject* o;
			RE::NiPoint3    world, bound;
			float           radius;
		};
		std::vector<SkySaved> g_skySaved;

		void CollectSky(RE::NiAVObject* a_o, std::vector<RE::NiAVObject*>& a_out, int a_depth)
		{
			if (!a_o || a_depth > 6 || std::find(a_out.begin(), a_out.end(), a_o) != a_out.end()) {
				return;
			}
			a_out.push_back(a_o);
			if (auto* n = a_o->AsNode()) {
				auto& ch = n->GetChildren();
				for (decltype(ch.size()) i = 0; i < ch.size(); ++i) {
					CollectSky(ch[i].get(), a_out, a_depth + 1);
				}
			}
		}

		void ShiftSky(const Vec3& a_delta)
		{
			auto* sky = RE::Sky::GetSingleton();
			if (!sky || !g_skySaved.empty()) {
				return;
			}
			std::vector<RE::NiAVObject*> all;
			CollectSky(sky->root.get(), all, 0);
			CollectSky(sky->moonsRoot.get(), all, 0);
			CollectSky(sky->auroraRoot.get(), all, 0);
			const RE::NiPoint3 d = ToNi(a_delta);
			for (auto* o : all) {
				g_skySaved.push_back({ o, o->world.translate, o->worldBound.center, o->worldBound.radius });
				o->world.translate = o->world.translate + d;
				o->worldBound.center = o->worldBound.center + d;
				o->worldBound.radius = (std::max)(o->worldBound.radius, 1.0e7f);
			}
		}

		void RestoreSky()
		{
			for (auto& s : g_skySaved) {
				s.o->world.translate = s.world;
				s.o->worldBound.center = s.bound;
				s.o->worldBound.radius = s.radius;
			}
			g_skySaved.clear();
		}

		// The picture's fog repeats Community Shaders' fog step (2026-12-02). Without CS the plain game fogs differently
		// and the copy turned distant things nearly black in rain (2026-12-03, 1.6.1170 and 1.7.104 with CS off; with CS on it
		// matches the real haze). So: fog only with CS loaded; without it the picture stays unfogged (crisp), as before 12-02.
		bool DetectCommunityShaders()
		{
			static const bool loaded = [] {
				const bool l = GetModuleHandleW(L"CommunityShaders.dll") != nullptr;
				logger::info("[view-fog] Community Shaders {}: picture fog {}", l ? "loaded" : "not loaded", l ? "available" : "off (needs Community Shaders)");
				return l;
			}();
			return loaded;
		}

		// The real sun's glint on a see-through ball (2026-12-03; replaces the painted one, which shone the same in rain,
		// at night and indoors). Direction: the sun's own node from the sky's centre (the sky dome is centred on the
		// camera, so this is the way to the sun). Strength: SeeThroughSunGlint x the weather's sun glare vs SkyrimClear's (its DATA
		// field, 0..255; blended across a weather change as the sky blends them), faded in over the first few degrees
		// above the horizon. None indoors (the sky is not the full sky there) or with the sun below the horizon.
		float SunGlint(Vec3& a_dir)
		{
			const float want = Settings::Get().seeThroughSunGlint;
			auto*       sky = RE::Sky::GetSingleton();
			auto*       sun = sky ? sky->sun : nullptr;
			if (want <= 0.0f || !sky || !sun || !sun->sunBaseNode || !sky->root || sky->mode.get() != RE::Sky::Mode::kFull) {
				return 0.0f;
			}
			const Vec3 d = ToVec(sun->sunBaseNode->world.translate) - ToVec(sky->root->world.translate);
			if (portal::Length(d) < 1.0f) {
				return 0.0f;
			}
			a_dir = portal::Normalized(d);
			const auto glareOf = [](const RE::TESWeather* a_w) { return a_w ? static_cast<std::uint8_t>(a_w->data.sunGlare) / 255.0f : 0.0f; };
			const float cur = glareOf(sky->currentWeather);
			const float pct = std::clamp(sky->currentWeatherPct, 0.0f, 1.0f);
			const float glare = sky->lastWeather && pct < 1.0f ? glareOf(sky->lastWeather) * (1.0f - pct) + cur * pct : cur;
			const float horizon = std::clamp(a_dir.z / 0.1f, 0.0f, 1.0f);  // fades in over the first ~6 degrees
			// Glare is measured against the brightest vanilla day (2026-12-03, user: "more like 1.2 on a bright day", the old
			// painted glint): SkyrimClear's sun glare is 191 of 255, regional clear skies 140-166, cloudy 153, fog and storms 0
			// (read from Skyrim.esm). So the slider is the glint on SkyrimClear; brighter modded weathers stop there.
			constexpr float kBrightestDay = 191.0f / 255.0f;
			const float strength = want * std::min(glare / kBrightestDay, 1.0f) * horizon;
			if (Settings::Get().seeThroughDebug) {
				static std::chrono::steady_clock::time_point last;
				if (const auto now = std::chrono::steady_clock::now(); now - last > std::chrono::seconds(5)) {
					last = now;
					logger::info("[view-sun] weather {:08X} glare {:.2f} (last {:08X}, blend {:.2f}), sun dir ({:.2f}, {:.2f}, {:.2f}), "
								 "engine glareScale {:.2f} -> glint {:.2f}",
						sky->currentWeather ? sky->currentWeather->GetFormID() : 0, glare, sky->lastWeather ? sky->lastWeather->GetFormID() : 0, pct,
						a_dir.x, a_dir.y, a_dir.z, sun->glareScale, strength);
				}
			}
			return strength;
		}

		// The other sphere's flame sits right behind the virtual camera's plane, dead centre in the picture:
		// both visuals stay out of the pass (the real frame draws them).
		RE::NiAVObject* g_hidden[2]{};
		bool            g_wasHidden[2]{};

		void HideVisuals(int a_only)
		{
			for (int k = 0; k < 2; ++k) {
				if (k != a_only) {
					continue;
				}
				g_hidden[k] = Portals::Get().GetVisual3D(static_cast<Color>(k));
				if (g_hidden[k]) {
					g_wasHidden[k] = g_hidden[k]->flags.any(RE::NiAVObject::Flag::kHidden);
					g_hidden[k]->flags.set(RE::NiAVObject::Flag::kHidden);
				}
			}
		}

		void ShowVisuals()
		{
			for (int k = 0; k < 2; ++k) {
				if (g_hidden[k] && !g_wasHidden[k]) {
					g_hidden[k]->flags.reset(RE::NiAVObject::Flag::kHidden);
				}
				g_hidden[k] = nullptr;
			}
		}

		// In first person the engine draws only your arms (and the quiver that hangs on them); the full body is
		// hidden. A ball that shows where you stand would show floating hands. For the passes the third-person
		// body is shown and the first-person arms hidden; the real view gets its own back right after.
		RE::NiAVObject* g_selfBody{ nullptr };
		RE::NiAVObject* g_selfArms{ nullptr };
		bool            g_bodyWasHidden{ false };
		bool            g_armsWasHidden{ false };

		void SwapSelfView()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* camera = RE::PlayerCamera::GetSingleton();
			if (!player || !camera || !camera->IsInFirstPerson()) {
				return;
			}
			auto* body = player->Get3D(false);
			auto* arms = player->Get3D(true);
			if (!body || !arms || body == arms) {
				return;
			}
			g_selfBody = body;
			g_selfArms = arms;
			g_bodyWasHidden = body->flags.any(RE::NiAVObject::Flag::kHidden);
			g_armsWasHidden = arms->flags.any(RE::NiAVObject::Flag::kHidden);
			body->flags.reset(RE::NiAVObject::Flag::kHidden);
			arms->flags.set(RE::NiAVObject::Flag::kHidden);
		}

		void RestoreSelfView()
		{
			if (g_selfBody && g_selfArms) {
				if (g_bodyWasHidden) {
					g_selfBody->flags.set(RE::NiAVObject::Flag::kHidden);
				}
				if (!g_armsWasHidden) {
					g_selfArms->flags.reset(RE::NiAVObject::Flag::kHidden);
				}
			}
			g_selfBody = g_selfArms = nullptr;
		}

		// The engine keeps water in targets of its own (this frame's and the last one's, for its temporal
		// smoothing) and blends them into the picture it is drawing. They hold the REAL view's water, at its place
		// on the screen: a pass for a ball got the river behind the ball painted into its picture.
		struct WaterTarget
		{
			int         index;
			const char* name;
		};
		constexpr WaterTarget kWaterTargets[] = {
			{ RE::RENDER_TARGETS::kWATER_1, "water_1" },
			{ RE::RENDER_TARGETS::kWATER_2, "water_2" },
		};

		// Debug: the Print Screen key (cull tests on) also writes those targets and the main one to
		// PortalSpheres_dumps as raw rows, to see what the engine keeps in them.
		// g_dumping: declared above, with the visit trace
		int  g_dumpSerial{ 0 };

		// once a frame, before anything of ours is drawn
		void DumpBeginFrame()
		{
			static std::chrono::steady_clock::time_point last;
			const auto                                   now = std::chrono::steady_clock::now();
			g_dumping = g_cullTestsOn && (GetAsyncKeyState(VK_SNAPSHOT) & 0x8000) && now - last > std::chrono::seconds(3);
			if (g_dumping) {
				last = now;
				++g_dumpSerial;
				std::error_code ec;
				std::filesystem::create_directories(g_dumpDir, ec);
			}
			g_traceFrame = g_dumping;
			g_traceSerial = g_dumpSerial;
		}

		// TEST (2026-11-30): what a picture's cull leaves behind ON THE OBJECTS. Every node and geometry under the
		// scene root is copied (first kSnapBytes bytes) before the first picture and after each picture of a captured
		// frame, and the words that changed are counted per object type and offset (NNN_nodes.txt). The second
		// picture loses loaded-cell objects only after a first picture (docs/CULL-BUG.md), so whatever the first
		// writes into the objects and the second reads is the suspect. Needs no visible bug: it is written every frame.
		constexpr std::size_t kSnapBytes = 0x180;
		constexpr std::size_t kSnapMax = 200000;
		struct NodeSnap
		{
			std::vector<const RE::NiAVObject*> obj;
			std::vector<const char*>           type;
			std::vector<std::uint8_t>          bytes;
			std::string                        stage;
		};
		NodeSnap      g_snap;
		std::uint64_t g_snapFrame{ ~0ull };

		bool SafeCopy(void* a_dst, const void* a_src, std::size_t a_n)
		{
			__try {
				std::memcpy(a_dst, a_src, a_n);
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		const char* SafeTypeName(const RE::NiAVObject* a_obj)
		{
			__try {
				const auto* rtti = a_obj->GetRTTI();
				return rtti && rtti->name ? rtti->name : "?";
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return "?";
			}
		}

		void WriteVisits(const char* a_pass)
		{
			std::ofstream f(g_dumpDir + std::format("{:03}_visits_{}.txt", g_dumpSerial, a_pass));
			f << std::format("# {} nodes visited (NiNode::OnVisible) during {}, cull test {}, frame {}\n", g_visits.size(), a_pass, g_cullTest, g_frame);
			f << "# node parent type name | world bound centre x y z radius | flags\n";
			for (void* v : g_visits) {
				const auto*   p = static_cast<const std::uint8_t*>(v);
				void*         parent = nullptr;
				float         wb[4]{};
				std::uint32_t flags = 0;
				const char*   raw = nullptr;
				char          name[64]{};
				SafeCopy(&parent, p + 0x30, sizeof(parent));
				SafeCopy(wb, p + 0xE4, sizeof(wb));
				SafeCopy(&flags, p + 0xF4, sizeof(flags));
				SafeCopy(&raw, p + 0x10, sizeof(raw));
				if (raw) {
					SafeCopy(name, raw, sizeof(name) - 1);
				}
				f << std::format("{} {} {} {} | {:.0f} {:.0f} {:.0f} {:.0f} | {:08x}\n", v, parent, SafeTypeName(static_cast<const RE::NiAVObject*>(v)), name[0] ? name : "-",
					wb[0], wb[1], wb[2], wb[3], flags);
			}
			logger::info("[view-dump] {} visits during {} written", g_visits.size(), a_pass);
		}

		void TakeSnap(NodeSnap& a_out, const char* a_stage)
		{
			a_out = {};
			a_out.stage = a_stage;
			auto* root = static_cast<RE::NiAVObject*>(SceneNode());
			if (!root) {
				return;
			}
			std::vector<RE::NiAVObject*> stack{ root };
			std::unordered_set<const void*> props;
			// TEST (2026-11-30 night): each geometry's shader and alpha property too (BSShaderProperty keeps per-frame state
			// outside the node: lastRenderPassState +0x34, renderPassList +0x40, lastAccumulatedFrameCount +0x80). Only
			// their first kPropBytes are kept (the rest of a snapshot slot is zero), so a neighbour on the heap is not diffed.
			constexpr std::size_t kPropBytes = 0x90;
			auto addProp = [&](const void* a_prop) {
				if (!a_prop || !props.insert(a_prop).second || a_out.obj.size() >= kSnapMax) {
					return;
				}
				a_out.obj.push_back(static_cast<const RE::NiAVObject*>(a_prop));
				a_out.type.push_back(SafeTypeName(static_cast<const RE::NiAVObject*>(a_prop)));
				const std::size_t at = a_out.bytes.size();
				a_out.bytes.resize(at + kSnapBytes, 0);
				if (!SafeCopy(a_out.bytes.data() + at, a_prop, kPropBytes)) {
					std::memset(a_out.bytes.data() + at, 0, kSnapBytes);
				}
			};
			while (!stack.empty() && a_out.obj.size() < kSnapMax) {
				RE::NiAVObject* o = stack.back();
				stack.pop_back();
				if (!o) {
					continue;
				}
				a_out.obj.push_back(o);
				a_out.type.push_back(SafeTypeName(o));
				const std::size_t at = a_out.bytes.size();
				a_out.bytes.resize(at + kSnapBytes);
				if (!SafeCopy(a_out.bytes.data() + at, o, kSnapBytes)) {
					std::memset(a_out.bytes.data() + at, 0, kSnapBytes);
				}
				if (std::string_view(a_out.type.back()).find("Shape") != std::string_view::npos) {
					const void* gp[2]{};  // BSGeometry +0x120: alphaProperty, shaderProperty
					if (SafeCopy(gp, reinterpret_cast<const std::uint8_t*>(o) + 0x120, sizeof(gp))) {
						addProp(gp[1]);
						addProp(gp[0]);
					}
				}
				if (auto* n = o->AsNode()) {
					for (auto& c : n->GetChildren()) {
						if (c) {
							stack.push_back(c.get());
						}
					}
				}
			}
		}

		void DiffSnap(const NodeSnap& a_old, const NodeSnap& a_new, std::ofstream& f)
		{
			std::unordered_map<const RE::NiAVObject*, std::size_t> at;
			at.reserve(a_old.obj.size() * 2);
			for (std::size_t i = 0; i < a_old.obj.size(); ++i) {
				at.emplace(a_old.obj[i], i);
			}
			struct Hit
			{
				std::size_t count{ 0 };
				std::string examples;
			};
			std::map<std::pair<std::string, std::size_t>, Hit> hits;
			std::map<std::string, std::size_t>                  typeCount, changedObjs;
			std::size_t                                          matched = 0;
			for (std::size_t j = 0; j < a_new.obj.size(); ++j) {
				++typeCount[a_new.type[j]];
				const auto it = at.find(a_new.obj[j]);
				if (it == at.end()) {
					continue;
				}
				++matched;
				const auto* a = a_old.bytes.data() + it->second * kSnapBytes;
				const auto* b = a_new.bytes.data() + j * kSnapBytes;
				bool        any = false;
				for (std::size_t o = 0x10; o < kSnapBytes; o += 4) {  // 0x8 = reference count: skipped
					std::uint32_t va, vb;
					std::memcpy(&va, a + o, 4);
					std::memcpy(&vb, b + o, 4);
					if (va == vb) {
						continue;
					}
					any = true;
					auto& h = hits[{ a_new.type[j], o }];
					if (h.count++ < 3) {
						const char* nm = "";
						const auto* obj = a_new.obj[j];
						const char* raw = nullptr;
						SafeCopy(&raw, reinterpret_cast<const std::uint8_t*>(obj) + 0x10, sizeof(raw));  // NiObjectNET::name (BSFixedString data)
						char buf[64]{};
						if (raw) {
							SafeCopy(buf, raw, sizeof(buf) - 1);
						}
						nm = buf;
						h.examples += std::format(" [{} {:08x}->{:08x}]", nm, va, vb);
					}
				}
				if (any) {
					++changedObjs[a_new.type[j]];
				}
			}
			f << std::format("==== {} -> {}: {} objects then, {} now, {} matched ====\n", a_old.stage, a_new.stage, a_old.obj.size(), a_new.obj.size(), matched);
			std::vector<std::pair<std::pair<std::string, std::size_t>, Hit>> sorted(hits.begin(), hits.end());
			std::sort(sorted.begin(), sorted.end(), [](const auto& x, const auto& y) { return x.second.count > y.second.count; });
			for (const auto& [key, h] : sorted) {
				f << std::format("  {:<28} +{:03x}: {:6} of {:6} changed;{}\n", key.first, key.second, h.count, typeCount[key.first], h.examples);
			}
			{
				// fade family: how many are faded out now (currentFade +0x130), and which (prediction P1 for a bad capture)
				std::size_t fam = 0, zero = 0, low = 0;
				std::string ex;
				for (std::size_t j = 0; j < a_new.obj.size(); ++j) {
					const std::string_view t = a_new.type[j];
					if (t.find("Fade") == std::string_view::npos && t.find("Tree") == std::string_view::npos && t.find("LeafAnim") == std::string_view::npos) {
						continue;
					}
					++fam;
					float         fade;
					std::uint32_t stamp;
					std::memcpy(&fade, a_new.bytes.data() + j * kSnapBytes + 0x130, 4);
					std::memcpy(&stamp, a_new.bytes.data() + j * kSnapBytes + 0x13C, 4);
					if (fade < 0.5f) {
						++low;
						zero += fade <= 0.0f ? 1 : 0;
						if (low <= 15) {
							const char* raw = nullptr;
							SafeCopy(&raw, reinterpret_cast<const std::uint8_t*>(a_new.obj[j]) + 0x10, sizeof(raw));
							char buf[48]{};
							if (raw) {
								SafeCopy(buf, raw, sizeof(buf) - 1);
							}
							ex += std::format(" [{} {} fade {:.3f} stamp {:x}]", t, buf, fade, stamp);
						}
					}
				}
				f << std::format("  fade family: {} nodes, {} below 0.5, {} at 0 (frame counter now {:x});{}\n", fam, low, zero,
					*reinterpret_cast<const std::uint32_t*>(REL::ID(390886).address()), ex);
			}
			{
				// TEST (2026-11-30 night): shader property bookkeeping now (absolute values, for a bad-vs-good comparison):
				// the most common values of lastRenderPassState (+0x34) and lastAccumulatedFrameCount (+0x80), and how many
				// have an empty render pass list (+0x40)
				std::map<std::uint32_t, std::size_t> rps, acc;
				std::size_t                          n = 0, emptyList = 0;
				for (std::size_t j = 0; j < a_new.obj.size(); ++j) {
					if (std::string_view(a_new.type[j]).find("ShaderProperty") == std::string_view::npos) {
						continue;
					}
					++n;
					const auto*   b = a_new.bytes.data() + j * kSnapBytes;
					std::uint32_t v34, v80;
					std::uint64_t head;
					std::memcpy(&v34, b + 0x34, 4);
					std::memcpy(&v80, b + 0x80, 4);
					std::memcpy(&head, b + 0x40, 8);
					++rps[v34];
					++acc[v80];
					emptyList += head == 0 ? 1 : 0;
				}
				auto top = [](const std::map<std::uint32_t, std::size_t>& m) {
					std::vector<std::pair<std::size_t, std::uint32_t>> v;
					for (const auto& [k, c] : m) {
						v.emplace_back(c, k);
					}
					std::sort(v.rbegin(), v.rend());
					std::string s;
					for (std::size_t i = 0; i < v.size() && i < 8; ++i) {
						s += std::format(" {:x}x{}", v[i].second, v[i].first);
					}
					return s + std::format(" ({} distinct)", v.size());
				};
				f << std::format("  shader properties at {}: {}; render pass list empty {}; lastRenderPassState{}; lastAccumulatedFrameCount{}\n", a_new.stage, n, emptyList, top(rps), top(acc));
			}
			f << "  objects with any change, by type:";
			for (const auto& [t, n] : changedObjs) {
				f << std::format(" {} {}/{};", t, n, typeCount[t]);
			}
			f << "\n";
		}

		void NodeSnapshot(const char* a_stage)
		{
			if (!g_dumping) {
				return;
			}
			NodeSnap now;
			TakeSnap(now, a_stage);
			if (g_snapFrame == g_frame && !g_snap.obj.empty()) {
				std::ofstream f(g_dumpDir + std::format("{:03}_nodes.txt", g_dumpSerial), std::ios::app);
				DiffSnap(g_snap, now, f);
			}
			g_snap = std::move(now);
			g_snapFrame = g_frame;
			logger::info("[view-dump] node snapshot at {}: {} objects", a_stage, g_snap.obj.size());
		}

		// TEST (2026-11-29): raw state that persists between pictures and frames, for comparing a capture where the
		// second picture loses everything above the water with one where it does not. Both engine cull objects are
		// static (ids 414842 / 414845, picked by the cull context's byte 0x5C); ours are the accumulators.
		void DumpState(const char* a_stage)
		{
			if (!g_dumping) {
				return;
			}
			const auto path = g_dumpDir + std::format("{:03}_state.txt", g_dumpSerial);
			std::ofstream f(path, std::ios::app);
			f << "==== " << a_stage << ", cull test " << g_cullTest << ", frame " << g_frame << " ====\n";
			auto hex = [&](const char* a_name, const void* a_base, std::size_t a_from, std::size_t a_to) {
				if (!a_base) {
					f << a_name << ": none\n";
					return;
				}
				f << a_name << std::format(" [{:#x}..{:#x})\n", a_from, a_to);
				const auto* p = static_cast<const std::uint8_t*>(a_base);
				for (std::size_t o = a_from; o < a_to; o += 16) {
					f << std::format("  {:06x}:", o);
					for (std::size_t k = 0; k < 16; k += 4) {
						std::uint32_t v;
						std::memcpy(&v, p + o + k, 4);
						f << std::format(" {:08x}", v);
					}
					f << "\n";
				}
			};
			for (const auto [name, id] : { std::pair{ "cull object A (id 414842)", 414842ull }, std::pair{ "cull object B (id 414845)", 414845ull } }) {
				const void* obj = reinterpret_cast<const void*>(REL::ID(id).address());
				hex(name, obj, 0x0, 0x130);
				hex(name, obj, 0x30180, 0x30210);
			}
			{
				// TEST (2026-11-30): the WHOLE engine cull object A, binary, for a byte diff between pictures and between a bad
				// and a good capture (only its two ends are in the text above).
				const auto*        a = reinterpret_cast<const std::uint8_t*>(REL::ID(414842).address());
				std::vector<std::uint8_t> buf(0x30210);
				if (SafeCopy(buf.data(), a, buf.size())) {
					std::string tag(a_stage);
					std::replace(tag.begin(), tag.end(), ' ', '_');
					std::ofstream b(g_dumpDir + std::format("{:03}_cullA_{}.bin", g_dumpSerial, tag), std::ios::binary);
					b.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
				}
			}
			hex("accumulator (shared)", g_acc, 0x0, 0x180);
			hex("pre-pass accumulator (shared)", g_accPre, 0x0, 0x180);
			for (int i = 0; i < 2; ++i) {
				hex(i == 0 ? "accumulator (test 3, blue)" : "accumulator (test 3, orange)", g_accOwn[i][0], 0x0, 0x180);
			}
			logger::info("[view-dump] state at {} written to {}", a_stage, path);
			if (std::string_view(a_stage).starts_with("after") || g_snapFrame != g_frame) {
				NodeSnapshot(a_stage);  // first call of the frame = the baseline; then after each picture
			}
		}

		void DumpTargets(const char* a_stage)
		{
			if (!g_dumping) {
				return;
			}
			const int serial = g_dumpSerial;
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!rd) {
				return;
			}
			ComPtr<ID3D11DeviceContext> ctx;
			Device()->GetImmediateContext(&ctx);
			std::error_code ec;
			std::filesystem::create_directories(g_dumpDir, ec);
			auto one = [&](int a_index, const char* a_name) {
				auto* tex = reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[a_index].texture);
				if (!tex) {
					logger::info("[view-dump] {} {}: no texture", a_stage, a_name);
					return;
				}
				D3D11_TEXTURE2D_DESC d{};
				tex->GetDesc(&d);
				D3D11_TEXTURE2D_DESC sd = d;
				sd.Usage = D3D11_USAGE_STAGING;
				sd.BindFlags = 0;
				sd.MiscFlags = 0;
				sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				ComPtr<ID3D11Texture2D> staging;
				if (d.SampleDesc.Count != 1 || FAILED(Device()->CreateTexture2D(&sd, nullptr, &staging))) {
					logger::info("[view-dump] {} {}: {}x{} format {} samples {}: cannot be read back", a_stage, a_name, d.Width, d.Height, static_cast<int>(d.Format), d.SampleDesc.Count);
					return;
				}
				ctx->CopyResource(staging.Get(), tex);
				D3D11_MAPPED_SUBRESOURCE m{};
				if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) {
					return;
				}
				const auto path = g_dumpDir + std::format("{:03}_{}_{}_{}x{}_fmt{}_pitch{}.bin", serial, a_stage, a_name, d.Width, d.Height, static_cast<int>(d.Format), m.RowPitch);
				if (std::ofstream f{ path, std::ios::binary }; f) {
					f.write(static_cast<const char*>(m.pData), static_cast<std::streamsize>(m.RowPitch) * d.Height);
				}
				ctx->Unmap(staging.Get(), 0);
				logger::info("[view-dump] wrote {}", path);
			};
			one(kMainRT, "main");
			one(RE::RENDER_TARGETS::kRAW_WATER, "raw_water");
			for (const auto& t : kWaterTargets) {
				one(t.index, t.name);
			}
		}

		// Debug: every render target and depth target the engine has, a quarter of the size, to find which one
		// carries something from one frame into the next.
		void DumpAll(const char* a_stage)
		{
			if (!g_dumping) {
				return;
			}
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!rd) {
				return;
			}
			ComPtr<ID3D11DeviceContext> ctx;
			Device()->GetImmediateContext(&ctx);
			std::error_code ec;
			std::filesystem::create_directories(g_dumpDir, ec);
			auto one = [&](ID3D11Texture2D* tex, const char* a_kind, int a_index) {
				if (!tex) {
					return;
				}
				D3D11_TEXTURE2D_DESC d{};
				tex->GetDesc(&d);
				D3D11_TEXTURE2D_DESC sd = d;
				sd.Usage = D3D11_USAGE_STAGING;
				sd.BindFlags = 0;
				sd.MiscFlags = 0;
				sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				ComPtr<ID3D11Texture2D> staging;
				if (d.SampleDesc.Count != 1 || d.ArraySize != 1 || d.Width < 64 || FAILED(Device()->CreateTexture2D(&sd, nullptr, &staging))) {
					logger::info("[view-dump] {} {} {}: {}x{} format {} samples {} array {}: skipped", a_stage, a_kind, a_index, d.Width, d.Height, static_cast<int>(d.Format), d.SampleDesc.Count, d.ArraySize);
					return;
				}
				ctx->CopyResource(staging.Get(), tex);
				D3D11_MAPPED_SUBRESOURCE m{};
				if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) {
					return;
				}
				const UINT bpp = m.RowPitch / d.Width;
				const auto path = g_dumpDir + std::format("{:03}_{}_{}{:03}_{}x{}_fmt{}_bpp{}.q", g_dumpSerial, a_stage, a_kind, a_index, (d.Width + 3) / 4, (d.Height + 3) / 4,
					static_cast<int>(d.Format), bpp);
				if (std::ofstream f{ path, std::ios::binary }; f && bpp > 0 && bpp <= 16) {
					for (UINT y = 0; y < d.Height; y += 4) {
						const char* row = static_cast<const char*>(m.pData) + static_cast<std::size_t>(y) * m.RowPitch;
						for (UINT x = 0; x < d.Width; x += 4) {
							f.write(row + static_cast<std::size_t>(x) * bpp, bpp);
						}
					}
				}
				ctx->Unmap(staging.Get(), 0);
			};
			for (int i = 0; i < RE::RENDER_TARGETS::kTOTAL; ++i) {
				one(reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[i].texture), "rt", i);
			}
			auto& dsd = RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData();
			for (int i = 0; i < RE::RENDER_TARGETS_DEPTHSTENCIL::kTOTAL; ++i) {
				one(reinterpret_cast<ID3D11Texture2D*>(dsd.depthStencils[i].texture), "ds", i);
			}
			logger::info("[view-dump] wrote every target at stage {}", a_stage);
		}

		// For the passes, every target that holds the real view's water shape at the start of the frame (capture of
		// screenshot 134: the shape matches exactly in these and nowhere else) is emptied, and given back to the real
		// frame afterwards (it needs last frame's for its smoothing):
		//   kWATER_1 / kWATER_2: the water images;
		//   kNORMAL_TAAMASK_SSRMASK and its swap: blue channel = the water mask for TAA / SSR;
		//   depth-stencil kMAIN_COPY: stencil 4/5 = water.
		// kMAIN's alpha also has the shape, but the pass clears kMAIN itself.
		//
		struct CutSlot
		{
			int  index;
			bool depth;  // a depth-stencil target (else a render target)
		};
		constexpr CutSlot kCutSlots[] = {
			{ RE::RENDER_TARGETS::kWATER_1, false },
			{ RE::RENDER_TARGETS::kWATER_2, false },
			{ RE::RENDER_TARGETS::kNORMAL_TAAMASK_SSRMASK, false },
			{ RE::RENDER_TARGETS::kNORMAL_TAAMASK_SSRMASK_SWAP, false },
			{ RE::RENDER_TARGETS_DEPTHSTENCIL::kMAIN_COPY, true },
		};
		constexpr int kCutCount = static_cast<int>(std::size(kCutSlots));

		// Water in a picture, when the water stage hook is installed: the full water technique drawn straight into the
		// picture, with three things put right for the pass:
		//   - no blend with last frame's water (the secondary-view switch is held on while drawing);
		//   - the picture's camera made current and the per-frame constants uploaded before the water is drawn
		//     (the stage hook), so the water's view direction and depth are worked out for the right eye point;
		//   - the depth the water measures against copied after the depth pre-pass, before the solid stage stamps
		//     the water's own surface into the depth buffer; the colour it refracts copied when the stage starts.
		// Without the hook: the engine's own simple water for views that are not the screen's (clean, but flat and
		// without sparkle), by holding the secondary-view switch for the whole pass.
		bool SimpleWaterOn() { return !g_origWaterStage; }
		bool FullWaterOn() { return g_origWaterStage != nullptr; }

		// the secondary-view switch, held on for part of a pass (see SimpleWaterOn / FullWaterOn)
		// the "frame constants may be uploaded" byte, held on for a pass
		std::uint8_t g_frameOpenWas{ 0 };

		void ReleaseFrameConstants()
		{
			if (g_frameOpenHeld) {
				*reinterpret_cast<std::uint8_t*>(REL::ID(Id(kIdFrameConstantsOpen)).address()) = g_frameOpenWas;
				g_frameOpenHeld = false;
			}
		}

		bool         g_secondaryHeld{ false };
		std::uint8_t g_secondaryWas{ 0 };

		void HoldSecondaryView()
		{
			if (!g_secondaryHeld) {
				auto* flag = reinterpret_cast<std::uint8_t*>(REL::ID(Id(kIdSecondaryView)).address());
				g_secondaryWas = *flag;
				*flag = 1;
				g_secondaryHeld = true;
			}
		}

		void ReleaseSecondaryView()
		{
			if (g_secondaryHeld) {
				*reinterpret_cast<std::uint8_t*>(REL::ID(Id(kIdSecondaryView)).address()) = g_secondaryWas;
				g_secondaryHeld = false;
			}
		}

		ComPtr<ID3D11Texture2D> g_waterSave[kCutCount];
		bool                    g_slotSaved[kCutCount]{};
		bool                    g_waterSaved{ false };

		// a same-sized texture to keep a copy of a_tex in; false if there cannot be one
		bool SaveSlot(ComPtr<ID3D11Texture2D>& a_slot, ID3D11Texture2D* a_tex)
		{
			D3D11_TEXTURE2D_DESC d{};
			a_tex->GetDesc(&d);
			if (a_slot) {
				D3D11_TEXTURE2D_DESC have{};
				a_slot->GetDesc(&have);
				if (have.Width != d.Width || have.Height != d.Height || have.Format != d.Format) {
					a_slot.Reset();
				}
			}
			if (!a_slot) {
				d.BindFlags = 0;
				d.MiscFlags = 0;
				d.Usage = D3D11_USAGE_DEFAULT;
				d.CPUAccessFlags = 0;
				if (d.SampleDesc.Count != 1 || d.ArraySize != 1 || FAILED(Device()->CreateTexture2D(&d, nullptr, &a_slot))) {
					return false;
				}
			}
			return true;
		}

		// Before EVERY pass: the second pass would otherwise inherit the first pass's water, normals and stencil
		// (screenshot 136: Orange's picture got Blue's box). Saved only before the first.
		void WaterSaveAndClear()
		{
			const bool save = !g_waterSaved;
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!rd) {
				return;
			}
			ComPtr<ID3D11DeviceContext> ctx;
			Device()->GetImmediateContext(&ctx);
			auto& dsd = RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData();
			// a target is emptied only if it was saved this frame (so it can be given back)
			for (int k = 0; k < kCutCount; ++k) {
				const auto& s = kCutSlots[k];
				ID3D11Texture2D*        tex = nullptr;
				ID3D11RenderTargetView* rtv = nullptr;
				ID3D11DepthStencilView* dsv = nullptr;
				if (s.depth) {
					tex = reinterpret_cast<ID3D11Texture2D*>(dsd.depthStencils[s.index].texture);
					dsv = reinterpret_cast<ID3D11DepthStencilView*>(dsd.depthStencils[s.index].views[0]);
				} else {
					tex = reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[s.index].texture);
					rtv = reinterpret_cast<ID3D11RenderTargetView*>(rd->renderTargets[s.index].RTV);
				}
				if (!tex || (!rtv && !dsv)) {
					continue;
				}
				bool savedElsewhere = false;
				for (int j = 0; j < k; ++j) {
					savedElsewhere |= kCutSlots[j].index == s.index && kCutSlots[j].depth == s.depth && g_slotSaved[j];
				}
				if (save && !savedElsewhere) {
					g_slotSaved[k] = SaveSlot(g_waterSave[k], tex);
					if (g_slotSaved[k]) {
						ctx->CopyResource(g_waterSave[k].Get(), tex);
					}
				}
				if (!g_slotSaved[k] && !savedElsewhere) {
					continue;
				}
				if (rtv) {
					const FLOAT none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
					ctx->ClearRenderTargetView(rtv, none);
				} else {
					ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_STENCIL, 1.0f, 0);
				}
			}
			g_waterSaved = true;
		}

		void WaterRestore()
		{
			if (!g_waterSaved) {
				return;
			}
			g_waterSaved = false;
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!rd) {
				return;
			}
			ComPtr<ID3D11DeviceContext> ctx;
			Device()->GetImmediateContext(&ctx);
			auto& dsd = RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData();
			for (int k = 0; k < kCutCount; ++k) {
				const auto& s = kCutSlots[k];
				auto*       tex = s.depth ? reinterpret_cast<ID3D11Texture2D*>(dsd.depthStencils[s.index].texture) : reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[s.index].texture);
				if (tex && g_slotSaved[k]) {
					ctx->CopyResource(tex, g_waterSave[k].Get());
				}
				g_slotSaved[k] = false;
			}
		}

		// ---- one virtual pass ----
		struct PassArgs
		{
			int          index;
			const Portal* A;  // the sphere being looked at
			const Portal* B;  // the other one: the camera is carried there
			const CamInfo* cam;
			portal::Mat3 R;   // A -> B rotation (facing mode only)
			bool         linked;  // one shared space: the camera is the real one moved by (B - A), not turned
			float        l, r, b, t;
			bool         ok;
			const char*  why;
		};

		bool RunPass(PassArgs& a)
		{
			a.why = "";
			auto* mainCam = RE::Main::WorldRootCamera();
			void* scene = SceneNode();
			if (!mainCam || !scene || *reinterpret_cast<std::uintptr_t*>(scene) != RE::VTABLE_ShadowSceneNode[0].address()) {
				a.why = "no world camera or shadow scene node";
				return false;
			}
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!rd || !rd->renderTargets[kMainRT].texture) {
				a.why = "no main render target";
				return false;
			}
			auto* mainTex = reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[kMainRT].texture);
			if (!EnsureTextures(mainTex)) {
				a.why = "no view texture";
				return false;
			}
			const Portal& A = *a.A;
			const Portal& B = *a.B;
			const CamInfo& main = *a.cam;

			// the main camera carried through the pair
			// The view is the world as seen from the exit sphere, looking out in the carried direction: the camera
			// sits in B's plane (one radius in front of the surface the sphere hangs on, so the ground and walls
			// around it are seen from outside) and follows only your sideways movement, scaled down and limited.
			// A rigid carry would put it behind the exit, inside the ground or wall, which then needed a clip
			// plane that also cut away terrain that really lies in front of the exit.
			Vec3 pos, f, u, rg;
			if (a.linked) {
				// You look out of the other sphere: the camera is AT it, looking the way you look. Nothing is turned, so
				// there is no up or down to get wrong. It is not moved by where you stand, so what is out there (the
				// sphere you look at, NPCs, you) stays where it really is and does not follow you. (A camera at "B plus
				// your offset from A" put the sphere you look at at the wrong place and in the middle of the picture.)
				pos = B.c;
				f = main.fwd;
				u = main.up;
				rg = main.right;
			} else {
			// The teleport's rotation turns a horizontal look into "up" or "down" for some pairs (a slope that
			// counts as a wall against flat ground: it maps compass north onto up). That suits a velocity, not
			// a view: you look level and the picture points at the ground. When it would tilt the view that
			// much, turn the view by the heading difference between the two spheres only.
			if (std::abs((a.R * main.fwd).z) > std::abs(main.fwd.z) + kMaxPitchGain) {
				const Vec3 an = portal::Normalized(Vec3{ -A.n.x, -A.n.y, 0.0f }, {});
				const Vec3 bn = portal::Normalized(Vec3{ B.n.x, B.n.y, 0.0f }, {});
				float      c = 1.0f, sn = 0.0f;
				if (portal::Length(Vec3{ A.n.x, A.n.y, 0.0f }) > 0.3f && portal::Length(Vec3{ B.n.x, B.n.y, 0.0f }) > 0.3f) {
					c = an.x * bn.x + an.y * bn.y;
					sn = an.x * bn.y - an.y * bn.x;
				}
				a.R = { { c, -sn, 0.0f }, { sn, c, 0.0f }, { 0.0f, 0.0f, 1.0f } };
			}
			const Vec3 off = a.R * (main.pos - A.c);
			Vec3       lat = (off - B.n * portal::Dot(off, B.n)) * kParallax;
			if (const float len = portal::Length(lat); len > kMaxLateral * B.radius) {
				lat = lat * (kMaxLateral * B.radius / len);
			}
			pos = B.c + lat;
			f = portal::Normalized(a.R * main.fwd);
			u = portal::Normalized(a.R * main.up);
			rg = portal::Normalized(a.R * main.right);
			{
				// A rigid carry through a floor-to-floor (or ceiling-to-ceiling) pair is a half turn about a
				// horizontal axis, which leaves the picture upside down; the teleport itself leaves you upright
				// (it only turns the velocity). Roll the virtual camera about its own view axis to the upright
				// one. For a camera looking (nearly) straight up or down there is no horizon to follow: the
				// same pair gets a half roll, which is what the half turn needs and is continuous with the
				// upright rule just outside that cone.
				const float handed = portal::Dot(main.right, portal::Cross(main.fwd, main.up)) >= 0.0f ? 1.0f : -1.0f;
				const Vec3  worldUp{ 0.0f, 0.0f, 1.0f };
				if (std::abs(f.z) < 0.97f) {
					u = portal::Normalized(worldUp - f * f.z);
					rg = portal::Cross(f, u) * handed;
				} else if (portal::CompassPair(A.n, B.n) && (A.n.z > 0.0f) == (B.n.z > 0.0f)) {
					u = u * -1.0f;
					rg = rg * -1.0f;
				}
			}
			}

			if (!g_cam) {
				g_cam = static_cast<std::uint8_t*>(RE::malloc(sizeof(RE::NiCamera)));
			}
			std::memcpy(g_cam, mainCam, sizeof(RE::NiCamera));
			auto* cam = reinterpret_cast<RE::NiCamera*>(g_cam);
			*reinterpret_cast<volatile std::uint32_t*>(g_cam + 0x08) = 0x40000000u;  // reference count: never freed
			cam->parent = nullptr;
			cam->world.translate = ToNi(pos);
			cam->world.rotate.entry[0][0] = f.x;  cam->world.rotate.entry[0][1] = u.x;  cam->world.rotate.entry[0][2] = rg.x;
			cam->world.rotate.entry[1][0] = f.y;  cam->world.rotate.entry[1][1] = u.y;  cam->world.rotate.entry[1][2] = rg.y;
			cam->world.rotate.entry[2][0] = f.z;  cam->world.rotate.entry[2][1] = u.z;  cam->world.rotate.entry[2][2] = rg.z;
			const auto full = cam->GetRuntimeData2().viewFrustum;  // the full frustum: the picture stays aligned with the main view's pixels
			reinterpret_cast<CamUpdate_t>(REL::ID(Id(kIdCamUpdate)).address())(g_cam);

			const bool secondPicture = g_passInFrame++ > 0;
			RE::BSShaderAccumulator*& accSlot = g_cullTest == 3 ? g_accOwn[a.index][0] : g_acc;
			RE::BSShaderAccumulator*& preSlot = g_cullTest == 3 ? g_accOwn[a.index][1] : g_accPre;
			if (!accSlot) {
				accSlot = RE::BSShaderAccumulator::Create(0x63);
				if (!accSlot) {
					a.why = "accumulator creation failed";
					return false;
				}
				*reinterpret_cast<volatile std::uint32_t*>(reinterpret_cast<std::uint8_t*>(accSlot) + 0x08) = 0x40000000u;
			}
			auto* acc = reinterpret_cast<std::uint8_t*>(accSlot);
			if (!preSlot) {
				preSlot = RE::BSShaderAccumulator::Create(0x63);
				if (preSlot) {
					*reinterpret_cast<volatile std::uint32_t*>(reinterpret_cast<std::uint8_t*>(preSlot) + 0x08) = 0x40000000u;
				}
			}
			auto* pre = reinterpret_cast<std::uint8_t*>(preSlot);  // null: the colour pass runs alone

			// the main HDR colour and depth, as the engine binds them for its own passes
			ComPtr<ID3D11DeviceContext> d3d;
			Device()->GetImmediateContext(&d3d);
			auto* mgr = reinterpret_cast<void*>(REL::ID(Id(kIdManager)).address());
			auto* rend = reinterpret_cast<void*>(REL::ID(Id(kIdRenderer)).address());
			reinterpret_cast<SetRT_t>(REL::ID(Id(kIdSetRT)).address())(mgr, 0, kMainRT, kTargetMode, false);
			for (std::uint32_t slot = 1; slot < 8; ++slot) {
				reinterpret_cast<SetRT_t>(REL::ID(Id(kIdSetRT)).address())(mgr, slot, -1, kTargetMode, false);
			}
			reinterpret_cast<Viewport_t>(REL::ID(Id(kIdViewport)).address())(rend, 0, 0, true);
			reinterpret_cast<SetDS_t>(REL::ID(Id(kIdSetDepth)).address())(mgr, kMainDepth, kTargetMode, 0, false);
			reinterpret_cast<ApplyState_t>(REL::ID(Id(kIdApplyState)).address())(rend, false);
			PokeBeforeBind();
			ComPtr<ID3D11RenderTargetView> rtv;
			ComPtr<ID3D11DepthStencilView> dsv;
			d3d->OMGetRenderTargets(1, &rtv, &dsv);
			if (!rtv || !dsv) {
				a.why = "the engine bound no colour or depth target";
				return false;
			}
			const FLOAT col[4] = { kEmptyR, kEmptyG, kEmptyB, 1.0f };  // the picture's "nothing drawn here" colour; the ball shows the real scene there
			d3d->ClearRenderTargetView(rtv.Get(), col);
			d3d->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

			// Only the ball's part of the screen is ever looked at (the area the cull planes below are built for).
			// Everywhere else the depth buffer is set to "nearest", so nothing there passes the depth test and no
			// pixel is shaded: the sky, terrain and big rocks would otherwise fill the whole screen for a ball that
			// covers a few percent of it. (The engine's own states are left alone.)
			D3D11_RECT box{ 0, 0, static_cast<LONG>(g_w), static_cast<LONG>(g_h) };
			{
				const float mx = 0.10f * (a.r - a.l), my = 0.10f * (a.t - a.b);
				const float sx = static_cast<float>(g_w) / (full.fRight - full.fLeft), sy = static_cast<float>(g_h) / (full.fTop - full.fBottom);
				const LONG  w = static_cast<LONG>(g_w), h = static_cast<LONG>(g_h);
				box.left = std::clamp(static_cast<LONG>(std::floor((a.l - mx - full.fLeft) * sx)) - 2, 0L, w);
				box.right = std::clamp(static_cast<LONG>(std::ceil((a.r + mx - full.fLeft) * sx)) + 2, 0L, w);
				box.top = std::clamp(static_cast<LONG>(std::floor((full.fTop - (a.t + my)) * sy)) - 2, 0L, h);
				box.bottom = std::clamp(static_cast<LONG>(std::ceil((full.fTop - (a.b - my)) * sy)) + 2, 0L, h);
				if (box.left >= box.right || box.top >= box.bottom) {
					box = { 0, 0, w, h };
				}
				ComPtr<ID3D11DeviceContext1> d3d1;
				if ((box.right - box.left < w || box.bottom - box.top < h) && SUCCEEDED(d3d.As(&d3d1))) {
					const FLOAT open[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
					d3d->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.0f, 0);
					d3d1->ClearView(dsv.Get(), open, &box, 1);
				}
			}

			// the sun's screen-space shadow mask belongs to the real camera: show the picture fully lit
			if (auto* rtvMask = reinterpret_cast<ID3D11RenderTargetView*>(rd->renderTargets[RE::RENDER_TARGETS::kSHADOW_MASK].RTV)) {
				const FLOAT lit[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
				d3d->ClearRenderTargetView(rtvMask, lit);
			}

			// Linked: everything nearer than the ball (measured along the view direction, from the front of the
			// ball) is on the near side of B and is not seen through it. A plane across the view at that depth is
			// armed as an oblique near plane, before the engine builds the camera matrices, and as the cull's near plane.
			float clipDepth = full.fNear;
			bool  clip = false;
			if (a.linked) {
				const float t0 = portal::Dot(B.c - pos, f) - B.radius;
				if (t0 > full.fNear * 1.5f) {
					clipDepth = t0;
					clip = true;
				}
			}
			g_obl = Oblique{};
			if (clip) {
				g_obl.active = true;
				g_obl.n = f;
				g_obl.dRel = -clipDepth;
				g_obl.fwd = f;
				g_obl.up = u;
				g_obl.right = rg;
				g_obl.tl = full.fLeft;
				g_obl.tr = full.fRight;
				g_obl.tb = full.fBottom;
				g_obl.tt = full.fTop;
				g_obl.nearD = full.fNear;
				g_obl.farD = full.fFar;
			}

			auto** accVt = *reinterpret_cast<void***>(acc);
			reinterpret_cast<StartAcc_t>(accVt[0x25])(acc, g_cam);
			SetAccFields(acc, pos);

			// Facing mode: the other sphere's flame sits right behind the camera's plane, dead centre in the picture, so
			// both visuals stay out of it. Linked: the camera is where you stand relative to the other sphere, which is
			// then ahead of it exactly as this one is ahead of you, so its flame belongs in the picture: it is the other portal.
			// The picture is the view out of the exit sphere, so that sphere is not in it (the camera is where you would
			// stand relative to it, and its flame would fill the middle). The sphere you are looking at is an
			// ordinary object out there, like an NPC, and stays in.
			HideVisuals(1 - a.index);
			ShiftSky(pos - main.pos);

			// cull planes: the pyramid through the portal's screen rectangle, and the near plane (the clip depth)
			alignas(16) std::uint8_t planeBuf[0x70]{};
			{
				const float mx = 0.10f * (a.r - a.l), my = 0.10f * (a.t - a.b);
				const float l = a.l - mx, rr = a.r + mx, b = a.b - my, t = a.t + my;
				g_rect[a.index][0] = l;
				g_rect[a.index][1] = rr;
				g_rect[a.index][2] = b;
				g_rect[a.index][3] = t;
				auto toWorld = [&](float x, float y, float z) { return portal::Normalized(f * x + u * y + rg * z); };
				Vec3 nrm[6] = { f, f * -1.0f, toWorld(-l, 0, 1), toWorld(rr, 0, -1), toWorld(t, -1, 0), toWorld(-b, 1, 0) };
				float d[6];
				for (int i = 0; i < 6; ++i) {
					d[i] = portal::Dot(nrm[i], pos);
				}
				d[0] = portal::Dot(f, pos) + clipDepth;
				d[1] -= full.fFar;
				for (int i = 0; i < 6; ++i) {
					const float rec[4] = { nrm[i].x, nrm[i].y, nrm[i].z, d[i] };
					std::memcpy(planeBuf + i * 16, rec, 16);
				}
				const std::uint32_t active = 0x01 | 0x04 | 0x08 | 0x10 | 0x20;  // near, left, right, top, bottom (no far)
				std::memcpy(planeBuf + 0x60, &active, 4);
				std::memcpy(planeBuf + 0x64, &active, 4);
			}

			auto cullInto = [&](void* a_acc) {
				alignas(16) std::uint8_t ctx[0x68]{};
				reinterpret_cast<CtxCtor_t>(REL::ID(Id(kIdCtxCtor)).address())(ctx);
				*reinterpret_cast<void**>(ctx + 0x00) = a_acc;
				*reinterpret_cast<void**>(ctx + 0x10) = g_cam;
				*reinterpret_cast<void**>(ctx + 0x18) = nullptr;
				*reinterpret_cast<void**>(ctx + 0x20) = &cam->GetRuntimeData2().viewFrustum;
				*reinterpret_cast<void**>(ctx + 0x28) = nullptr;
				*reinterpret_cast<void**>(ctx + 0x30) = nullptr;
				*reinterpret_cast<void**>(ctx + 0x38) = planeBuf;
				*reinterpret_cast<void**>(ctx + 0x40) = scene;
				*reinterpret_cast<void**>(ctx + 0x48) = nullptr;
				*reinterpret_cast<std::uint32_t*>(ctx + 0x50) = 3;  // ignore multi-bounds, as for the engine's cubemap
				ctx[0x5E] = 1;  // ignore preprocess: actors are tested like any node, not by the main camera's visibility flag
				ctx[0x5F] = 1;  // custom cull planes
				ctx[0x60] = 1;  // camera related updates
				if (secondPicture && g_cullTest == 4) {
					ctx[0x5C] = ctx[0x5C] ? 0 : 1;  // the engine keeps two cull objects; this byte picks one
				}
				if (secondPicture && g_cullTest == 5) {
					ctx[0x60] = 0;
				}
				reinterpret_cast<Cull_t>(REL::ID(Id(kIdCull)).address())(ctx, 0, 0);
			};

			// Water in the picture: always on (user, 2026-11-28; without it a river behind a portal shows through the
			// ball and water in it smears). See SimpleWaterOn / FullWaterOn.
			if (SimpleWaterOn()) {
				HoldSecondaryView();
			}

			// This picture's camera into the per-frame shader constants (see kIdUploadFrameConstants), and the engine's
			// own uploads inside the submits allowed.
			{
				auto* open = reinterpret_cast<std::uint8_t*>(REL::ID(Id(kIdFrameConstantsOpen)).address());
				g_frameOpenWas = *open;
				g_frameOpenHeld = true;
				*open = 1;
				reinterpret_cast<SetCameraData_t>(REL::ID(Id(kIdSetCameraData)).address())(reinterpret_cast<void*>(REL::ID(Id(kIdCameraState)).address()), g_cam, static_cast<std::uint32_t>(kSubmitFlags));
				reinterpret_cast<UploadFrameConstants_t>(REL::ID(Id(kIdUploadFrameConstants)).address())(rend, static_cast<std::uint32_t>(kSubmitFlags));
			}

			// TEST (2026-11-30 night): count (and in a capture frame list) every draw of both submits; see CountDraw
			const bool countDraws = g_cullTestsOn;
			const char* passName = a.index == 0 ? "pass_blue" : "pass_orange";
			if (countDraws && g_traceFrame) {
				g_allTrace.open(g_dumpDir + std::format("{:03}_draws_{}.txt", g_traceSerial, passName), std::ios::trunc);
				g_allTrace << std::format("# every draw of {}, cull test {}, {} picture of the frame, frame {}\n", passName, g_cullTest, secondPicture ? "second" : "first", g_frame);
				g_allTrace << "# d<n> kind count rt <4 targets> ds <depth> z<enable><write>f<func> st<enable>f<func>r<ref> wm<mask> bl<blend> cull<mode> vs ps\n";
			}
			auto submitCounted = [&](void* a_acc, std::uint32_t a_flags, const char* a_what) {
				if (countDraws) {
					if (g_allTrace.is_open()) {
						g_allTrace << "==== " << a_what << " submit ====\n";
					}
					g_drawCount = 0;
					TracePatch(d3d.Get(), true);
				}
				reinterpret_cast<Submit_t>(REL::ID(Id(kIdSubmit)).address())(g_cam, a_acc, a_flags);
				if (countDraws) {
					TracePatch(d3d.Get(), false);
					if (g_allTrace.is_open()) {
						g_allTrace << "==== end " << a_what << ": " << g_drawCount << " draws ====\n";
					}
				}
				return g_drawCount;
			};

			// depth pre-pass: alpha-tested geometry cut out in depth only
			bool prepass = false;
			g_passDraws[a.index][0] = g_passDraws[a.index][1] = -1;
			if (pre) {
				reinterpret_cast<Submit_t>(REL::ID(Id(kIdStartAccumulating)).address())(g_cam, pre, kPreStartFlags);
				SetAccFields(pre, pos);
				*reinterpret_cast<std::uint32_t*>(pre + 0x150) = kPreRenderMode;
				pre[0x5C] = 0;
				cullInto(pre);
				PokeBeforeSubmit(2);
				g_passDraws[a.index][0] = submitCounted(pre, kPreSubmitFlags, "pre-pass");
				PokeBeforeSubmit(1);
				d3d->ClearRenderTargetView(rtv.Get(), col);  // whatever the pre-pass drew into the colour target goes; its depth stays
				prepass = true;
				acc[0x5C] = 1;  // the colour pass tests depth EQUAL against the pre-pass
			}
			cullInto(acc);

			// Water refracts "the scene behind it" from copies the engine makes of the real view (colour and depth)
			// before it draws water; in a picture they would still hold the real view. The pass replaces them: the
			// depth right after its pre-pass (below), the colour when the water stage starts (Hook_WaterStage).
			g_stage.waterDepthTaken = false;
			const bool stageCopy = FullWaterOn();
			if (stageCopy) {
				HoldSecondaryView();
			}
			g_traceLabel = a.index == 0 ? "pass_blue" : "pass_orange";
			if (stageCopy && prepass) {
				// the engine's own moment for this copy: after the depth pre-pass, before the solid stage
				auto& dsd = RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData();
				auto* depthMain = reinterpret_cast<ID3D11Texture2D*>(dsd.depthStencils[RE::RENDER_TARGETS_DEPTHSTENCIL::kMAIN].texture);
				auto* depthPost = reinterpret_cast<ID3D11Texture2D*>(dsd.depthStencils[RE::RENDER_TARGETS_DEPTHSTENCIL::kPOST_ZPREPASS_COPY].texture);
				if (depthMain && depthPost) {
					D3D11_TEXTURE2D_DESC dm{}, dp{};
					depthMain->GetDesc(&dm);
					depthPost->GetDesc(&dp);
					if (dm.Width == dp.Width && dm.Height == dp.Height && dm.Format == dp.Format && dm.SampleDesc.Count == dp.SampleDesc.Count) {
						d3d->CopyResource(depthPost, depthMain);
						g_stage.waterDepthTaken = true;
					}
				}
			}
			if (stageCopy) {
				g_stage.box = box;
				g_stage.done = 0;
				g_stage.active = true;
			}
			PokeBeforeSubmit(2);
			g_passDraws[a.index][1] = submitCounted(acc, kSubmitFlags, "colour");
			PokeBeforeSubmit(1);
			if (g_allTrace.is_open()) {
				g_allTrace.close();
				logger::info("[view-dump] every draw of {} written (pre-pass {}, colour {})", passName, g_passDraws[a.index][0], g_passDraws[a.index][1]);
			}
			g_traceLabel = "real";
			ReleaseSecondaryView();
			ReleaseFrameConstants();
			if (stageCopy) {
				static int told = 0;
				if (told < 3) {
					++told;
					logger::info("[view] water stage copies: {} (colour {}, depth copy {}, post-prepass depth copy {})", g_stage.active ? "the stage was NOT reached" : "stage reached",
						(g_stage.done & 1) ? "done" : "NOT done", (g_stage.done & 2) ? "done" : "NOT done",
						g_stage.waterDepthTaken ? "taken after the pre-pass" : (g_stage.done & 4) ? "done at the stage (has the water surface in it)" : "NOT done");
				}
				g_stage.active = false;
			}
			if (prepass) {
				acc[0x5C] = 0;
			}
			g_obl.active = false;
			ShowVisuals();
			RestoreSky();
			if (Settings::Get().seeThroughFog && DetectCommunityShaders()) {
				FogPicture(clip ? clipDepth : full.fNear, full.fNear, full.fFar);  // the picture's depth is still in the main depth target
			}

			// Tunnel: the sphere you are looking at, seen from here, is a see-through ball too. It is an object at its
			// real place; what it shows is your own view: the last finished frame.
			if (a.linked && Settings::Get().seeThroughTunnel && g_prevSrv && g_prevValid) {
				const CamInfo vc{ pos, f, u, rg, full.fLeft, full.fRight, full.fBottom, full.fTop, full.fNear, full.fFar };
				const BallDraw ball{ A.c, A.radius, g_prevSrv.Get(), RimColour(a.index), 0.85f, 0.6f, 4.0f };
				DrawBalls(vc, &ball, 1);
			}

			// keep the picture before the real frame overwrites the target
			{
				const D3D11_BOX src{ static_cast<UINT>(box.left), static_cast<UINT>(box.top), 0, static_cast<UINT>(box.right), static_cast<UINT>(box.bottom), 1 };
				d3d->CopySubresourceRegion(g_tex[a.index].Get(), 0, src.left, src.top, 0, mainTex, 0, &src);  // only the part the ball looks at
			}

			if (Settings::Get().seeThroughDebug) {
				static std::chrono::steady_clock::time_point last[2];
				if (const auto now = std::chrono::steady_clock::now(); now - last[a.index] > std::chrono::seconds(1)) {
					last[a.index] = now;
					const float dist = portal::Length(A.c - main.pos);
					logger::info("[view-debug] {} ball: you ({:.0f}, {:.0f}, {:.0f}) looking ({:.2f}, {:.2f}, {:.2f}); the ball ({:.0f}, {:.0f}, {:.0f}) is {:.0f} away (radius {:.0f}, facing ({:.2f}, {:.2f}, {:.2f})); "
								 "picture camera ({:.0f}, {:.0f}, {:.0f}) looking ({:.2f}, {:.2f}, {:.2f}), other sphere ({:.0f}, {:.0f}, {:.0f}); rendered area l{:.3f} r{:.3f} b{:.3f} t{:.3f} "
								 "(screen l{:.3f} r{:.3f} b{:.3f} t{:.3f}); {} mode, near clip {}; cull test {}, {} picture of the frame; draws pre-pass {} colour {}",
						a.index == 0 ? "blue" : "orange", main.pos.x, main.pos.y, main.pos.z, main.fwd.x, main.fwd.y, main.fwd.z, A.c.x, A.c.y, A.c.z, dist, A.radius, A.n.x, A.n.y, A.n.z,
						pos.x, pos.y, pos.z, f.x, f.y, f.z, B.c.x, B.c.y, B.c.z, g_rect[a.index][0], g_rect[a.index][1], g_rect[a.index][2], g_rect[a.index][3],
						full.fLeft, full.fRight, full.fBottom, full.fTop, a.linked ? "linked" : "facing", clip ? "on" : "off", g_cullTest, secondPicture ? "second" : "first",
						g_passDraws[a.index][0], g_passDraws[a.index][1]);
				}
			}

			++g_passes;
			if (g_passes <= 4 || (g_passes % 1200) == 0) {
				logger::info("[view] pass {} portal {}: virtual camera ({:.0f}, {:.0f}, {:.0f}) forward ({:.2f}, {:.2f}, {:.2f}), screen rectangle l{:.2f} r{:.2f} b{:.2f} t{:.2f}", g_passes,
					a.index, pos.x, pos.y, pos.z, f.x, f.y, f.z, a.l, a.r, a.b, a.t);
			}
			return true;
		}

		// __try needs a function without C++ destructors.
		void GuardedPass(PassArgs* a)
		{
			__try {
				a->ok = RunPass(*a);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				a->ok = false;
				a->why = "exception";
				++g_exceptions;
				TraceUnpatchAll();
				ReleaseSecondaryView();
				ReleaseFrameConstants();
				g_stage.active = false;
				g_traceLabel = "real";
				ShowVisuals();
				RestoreSelfView();
				RestoreSky();
			}
		}

		void CullTestKey()
		{
			static bool was = false;
			const bool  down = g_cullTestsOn && (GetAsyncKeyState(VK_HOME) & 0x8000);
			if (down && !was) {
				g_cullTest = (g_cullTest + ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? kCullTestCount - 1 : 1)) % kCullTestCount;
				const std::string text = std::format("Portal cull test {}: {}", g_cullTest, CullTestName(g_cullTest));
				logger::info("[view] {}", text);
				SKSE::GetTaskInterface()->AddTask([text]() { RE::SendHUDMessage::ShowHUDMessage(text.c_str()); });
			}
			was = down;
		}

		void RenderViews()
		{
			g_valid[0] = g_valid[1] = false;
			g_passInFrame = 0;
			CullTestKey();
			++g_frame;
			DumpBeginFrame();
			DumpAll("start");
			if (g_disabled) {
				return;
			}
			auto&       portals = Portals::Get();
			const auto  blue = portals.GetPlaced(Color::kBlue);
			const auto  orange = portals.GetPlaced(Color::kOrange);
			if (!blue.active || !orange.active || portals.GateOpen(Color::kBlue) || portals.GateOpen(Color::kOrange)) {
				return;
			}
			CamInfo cam;
			if (!ReadCamera(cam)) {
				return;
			}
			const float  radius = Settings::Get().SphereRadiusUnits();
			const Portal P[2] = { MakePortal(blue, radius), MakePortal(orange, radius) };
			bool         ran = false;
			// SeeThroughAlternate (2026-11-30, the cull bug in docs/CULL-BUG.md): the SECOND picture of a frame can lose every
			// loaded-cell object; the first never does. So with both balls on screen only one picture is made per frame, in
			// turn, and the other ball shows its picture from the frame before (looked up through that frame's camera, so it
			// stays lined up). A ball with no picture from the last frame goes first. Cull test modes keep their own order.
			int only = -1;
			if (Settings::Get().seeThroughAlternate && g_cullTest == 0 && !g_dumping) {  // a capture frame (Print Screen) makes both pictures
				float      l2, r2, b2, t2;
				const bool on0 = PortalRect(P[0], cam, l2, r2, b2, t2);
				const bool on1 = PortalRect(P[1], cam, l2, r2, b2, t2);
				if (on0 && on1) {
					const bool fresh0 = g_lastGood[0] + 1 == g_frame;
					const bool fresh1 = g_lastGood[1] + 1 == g_frame;
					only = fresh0 == fresh1 ? (g_turn ^= 1) : (fresh0 ? 1 : 0);
				}
			}
			SwapSelfView();
			for (int step = 0; step < 2; ++step) {
				const int     i = g_cullTest == 2 ? 1 - step : step;
				const Portal& A = P[i];
				const Portal& B = P[1 - i];
				float         l, r, b, t;
				if (only >= 0 && i != only) {
					g_valid[i] = g_lastGood[i] + 1 == g_frame;  // last frame's picture, if there is one
					continue;
				}
				if (g_cullTest == 1 && i == 0) {
					float l2, r2, b2, t2;
					if (PortalRect(P[0], cam, l2, r2, b2, t2) && PortalRect(P[1], cam, l2, r2, b2, t2)) {
						continue;
					}
				}
				if (!PortalRect(A, cam, l, r, b, t)) {
					if (Settings::Get().seeThroughDebug) {
						static std::chrono::steady_clock::time_point last[2];
						if (const auto now = std::chrono::steady_clock::now(); now - last[i] > std::chrono::seconds(1)) {
							last[i] = now;
							logger::info("[view-debug] {} ball: no picture this frame (no screen area: off screen, behind you, or you are inside it; facing ({:.2f}, {:.2f}, {:.2f})); {:.0f} away, you look ({:.2f}, {:.2f}, {:.2f})",
								i == 0 ? "blue" : "orange", A.n.x, A.n.y, A.n.z, portal::Length(A.c - cam.pos), cam.fwd.x, cam.fwd.y, cam.fwd.z);
						}
					}
					continue;
				}
				// facing mode: the heading is the "travel" of the half turn a floor-to-floor pair makes, so the compass heading is kept
				const Vec3 heading = std::abs(cam.fwd.z) < 0.97f ? cam.fwd : cam.up;
				PassArgs   args{ i, &A, &B, &cam, portal::ExitRotation(A.n, B.n, { heading.x, heading.y, 0.0f }, Settings::Get().floorCompass), Settings::Get().linkedPortals, l, r, b, t, false, "" };
				ran = true;
				WaterSaveAndClear();
				DumpState(i == 0 ? "before pass_blue" : "before pass_orange");
				g_visits.clear();
				g_inPass = true;
				GuardedPass(&args);
				g_inPass = false;
				if (g_dumping) {
					WriteVisits(i == 0 ? "pass_blue" : "pass_orange");
				}
				DumpState(i == 0 ? "after pass_blue" : "after pass_orange");
				DumpTargets(i == 0 ? "pass_blue" : "pass_orange");
				DumpAll(i == 0 ? "pass_blue" : "pass_orange");
				if (g_exceptions >= 2) {
					g_disabled = true;
					logger::error("[view] the pass raised an exception twice; see-through views are off for this session");
					Failed();
					RestoreSelfView();
					WaterRestore();
					return;
				}
				if (!args.ok) {
					static int warned = 0;
					if (warned++ < 5) {
						logger::warn("[view] pass for portal {} not run: {}", i, args.why);
					}
					continue;
				}
				g_valid[i] = true;
				g_lastGood[i] = g_frame;
				g_picCam[i][0] = cam.fwd;
				g_picCam[i][1] = cam.up;
				g_picCam[i][2] = cam.right;
			}
			RestoreSelfView();
			WaterRestore();
			if (ran && (g_valid[0] || g_valid[1])) {
				// the real frame expects cleared targets: the passes left their picture in them
				ComPtr<ID3D11DeviceContext> d3d;
				Device()->GetImmediateContext(&d3d);
				auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
				auto* ds = &RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData().depthStencils[kMainDepth];
				auto* rtvT = rd ? reinterpret_cast<ID3D11RenderTargetView*>(rd->renderTargets[kMainRT].RTV) : nullptr;
				auto* dsvT = reinterpret_cast<ID3D11DepthStencilView*>(ds->views[0]);
				const FLOAT black[4] = { 0, 0, 0, 0 };
				if (rtvT) {
					d3d->ClearRenderTargetView(rtvT, black);
				}
				if (dsvT) {
					d3d->ClearDepthStencilView(dsvT, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
				}
				// the first-person arms' bone matrices are cached per frame: the first draw to build them wins,
				// and a virtual pass may have been it. Zero the frame ids so the real draw rebuilds them.
				if (auto* player = RE::PlayerCharacter::GetSingleton(); player) {
					std::function<void(RE::NiAVObject*, int)> reset = [&](RE::NiAVObject* o, int depth) {
						if (!o || depth > 48) {
							return;
						}
						if (auto* g = o->AsGeometry()) {
							if (auto* si = g->GetGeometryRuntimeData().skinInstance.get()) {
								si->frameID = 0;
							}
						}
						if (auto* n = o->AsNode()) {
							for (auto& c : n->GetChildren()) {
								reset(c.get(), depth + 1);
							}
						}
					};
					reset(player->Get3D(true), 0);
				}
			}
		}

		// ---- showing it ----
		constexpr const char* kHlsl = R"HLSL(
cbuffer CB : register(b0)
{
	float4 camPos;
	float4 camFwd;
	float4 camUp;
	float4 camRight;
	float4 frustum;   // left, right, bottom, top tangents
	float4 depthP;    // near, far
	float4 pc;        // the ball: centre, radius
	float4 pn;        // x = bend (0 flat .. 1 glass ball), y = gain, z = rim scale, w = brightness limit (0 = none, < 0 = a plain glowing orb)
	float4 rim;       // rim colour
	float4 dbgRect;   // debug: the area the picture was rendered for (left, right, bottom, top tangents)
	float4 dbg;       // x > 0.5 = debug marks on
	float4 shim;      // shimmer: x = strength (fraction of the ball's size, 0 = off), y = ripple size, z = clear centre (0..1), w = colour fringe
	float4 shimT;     // x = shimmer phase (seconds x speed), y = glass glint strength (SeeThroughGlint)
	float4 picFwd;    // the camera the picture was made for: the same as cam* when it was made this frame,
	float4 picUp;     // one frame older when the two balls take turns (SeeThroughAlternate). Looking up a direction
	float4 picRight;  // through the picture's own camera keeps a one-frame-old picture lined up while you turn.
	float4 sunL;      // the real sun's glint: xyz = direction to the sun (world), w = strength (0 = none: night, indoors, clouds)
};
Texture2D<float4> viewTex : register(t0);
SamplerState linClamp : register(s0);

struct VSOut
{
	float4 pos : SV_Position;
	float3 dir : TEXCOORD0;   // world-space ray direction with dot(dir, camFwd) = 1
};

VSOut VSMain(uint id : SV_VertexID)
{
	float2 q = float2((id & 1) ? 1.0 : -1.0, (id & 2) ? 1.0 : -1.0);
	float tx = lerp(frustum.x, frustum.y, 0.5 * (q.x + 1.0));
	float ty = lerp(frustum.z, frustum.w, 0.5 * (q.y + 1.0));
	VSOut o;
	o.pos = float4(q.x, q.y, 0.5, 1.0);
	o.dir = camFwd.xyz + camRight.xyz * tx + camUp.xyz * ty;
	return o;
}

struct PSOut
{
	float4 c : SV_Target;
	float  depth : SV_Depth;
};

// The pixel's ray against a sphere: the forward distance to its front, and half the chord (0 at the outline).
bool HitSphere(VSOut i, float4 sph, out float t, out float sq)
{
	float3 oc = camPos.xyz - sph.xyz;
	float a = dot(i.dir, i.dir);
	float b = dot(oc, i.dir);
	float cc = dot(oc, oc) - sph.w * sph.w;
	float disc = b * b - a * cc;
	t = 0.0;
	sq = 0.0;
	if (disc <= 0.0) return false;
	sq = sqrt(disc);
	t = (-b - sq) / a;
	return t > depthP.x;
}

float DepthOf(float t)
{
	float n = depthP.x, f = depthP.y;
	return saturate(f * (t - n) / (t * (f - n)));
}

// A glass ball: the ray is bent by the surface and the bent direction picks the pixel of the picture
// (rendered from a camera with the same frustum, so the same screen directions apply). The middle shows
// the straight view, the edge bends away like a crystal ball.
float4 BallColour(VSOut i, float4 sph, float4 rimC, float t, float sq)
{
	float a = dot(i.dir, i.dir);
	float3 P = camPos.xyz + i.dir * t;
	float3 N = normalize(P - sph.xyz);
	float3 V = normalize(i.dir);
	float ndv = saturate(dot(N, -V));

	// A gentle lens: no bend in the middle, the sampled direction tilts outward toward the rim by up to
	// about 0.45 * bend (tangent) there. (Real glass, refract() at 1.45, bent the edge rays by tens of
	// degrees: a fisheye far too strong.)
	float3 tn = N + V * ndv;
	float3 D = normalize(V + tn * (pn.x * 0.45));
	float df = dot(D, picFwd.xyz);
	float tx = dot(D, picRight.xyz) / max(df, 0.05);
	float ty = dot(D, picUp.xyz) / max(df, 0.05);
	float2 uv = float2((tx - frustum.x) / (frustum.y - frustum.x), (frustum.w - ty) / (frustum.w - frustum.z));
	// Shimmer (user's idea 2026-11-28, like the time wound's heat-haze warp, but inside our own drawing so it bends the
	// picture and no shader mod can change it): the picture is read a little off by a slow, moving ripple fixed to the
	// ball (s: position across the ball, -1..1), scaled to the ball's size on screen (sph.w / t), optionally weaker in
	// the middle, with the red and blue channels pulled slightly apart (a faint colour fringe).
	float2 duv = float2(0.0, 0.0);
	if (shim.x > 0.0) {
		float2 s = float2(dot(N, camRight.xyz), dot(N, camUp.xyz)) * shim.y;
		float  ph = shimT.x;
		float  w1 = sin(dot(s, float2(0.80, 0.60)) + ph * 1.30);
		float  w2 = sin(dot(s, float2(-0.55, 0.83)) * 1.37 - ph * 1.70);
		float  w3 = sin(dot(s, float2(0.28, -0.96)) * 0.83 + ph * 2.10);
		float  w4 = sin(dot(s, float2(-0.94, -0.34)) * 1.71 - ph * 0.90);
		float2 v = float2(w1 + 0.6 * w3, w2 + 0.6 * w4) / 1.6;
		float  weight = lerp(1.0, 1.0 - ndv, shim.z);
		float2 dtan = v * (shim.x * weight * sph.w / max(t, 1.0));
		duv = float2(dtan.x / (frustum.y - frustum.x), -dtan.y / (frustum.w - frustum.z));
		uv += duv;
	}
	// A pixel the picture never drew (cleared: ground nearer than the ball, holes where the culling dropped a
	// block) is see-through: the real scene shows behind the ball there, not black.
	uint tw, th;
	viewTex.GetDimensions(tw, th);
	float3 raw = viewTex.Load(int3(min(uint2(saturate(uv) * float2(tw, th)), uint2(tw - 1, th - 1)), 0)).rgb;
	const float3 kEmpty = float3(0.0173, 0.0031, 0.0229);
	float3 dEmpty = abs(raw - kEmpty);
	float emptiness = 1.0 - saturate(max(max(dEmpty.r, dEmpty.g), dEmpty.b) / 0.0015);
	float3 pic = viewTex.SampleLevel(linClamp, saturate(uv), 0).rgb;
	if (shim.x > 0.0 && shim.w > 0.0) {
		pic.r = viewTex.SampleLevel(linClamp, saturate(uv + duv * shim.w), 0).r;
		pic.b = viewTex.SampleLevel(linClamp, saturate(uv - duv * shim.w), 0).b;
	}
	pic *= pn.y;
	if (pn.w > 0.0) pic = min(pic, pn.www);
	float2 over = max(max(-uv, uv - 1.0), 0.0);     // how far the bent ray falls off the stored picture
	float off = df > 0.05 ? saturate(max(over.x, over.y) * 60.0) : 1.0;
	pic = lerp(pic, rimC.rgb * 0.15, off);
	if (pn.w < 0.0) pic = rimC.rgb * 0.7;           // a plain glowing orb

	float fres = pow(1.0 - ndv, 3.0);
	float3 col = pic * (1.0 - 0.5 * fres) + rimC.rgb * fres * 1.8 * pn.z;
	float3 L = normalize(float3(0.35, 0.25, 0.9));
	// A painted glass glint (a fixed direction, not the real sun: it ignored clouds, night and interiors, and at its old
	// strength 1.2 read as sun glare on an overcast day; user, 2026-12-03). Strength from SeeThroughGlint, live.
	col += pow(saturate(dot(N, normalize(L - V))), 80.0) * shimT.y;
	// The real sun's glint (2026-12-03): the sun's own direction, as bright as the weather lets the sun be.
	if (sunL.w > 0.0) col += pow(saturate(dot(N, normalize(sunL.xyz - V))), 80.0) * sunL.w;
	float cover = saturate(sq / (0.03 * sph.w * sqrt(a)));
	float alpha = cover * lerp(1.0, saturate(fres * 1.2), emptiness);
	if (dbg.x > 0.5) {
		// red: this pixel looks outside the area the picture was rendered for; green: nothing was drawn there
		bool outside = tx < dbgRect.x || tx > dbgRect.y || ty < dbgRect.z || ty > dbgRect.w;
		bool empty = emptiness > 0.5;
		if (outside || empty) {
			col = lerp(col, float3(outside ? 3.0 : 0.0, empty ? 2.0 : 0.0, 0.0), 0.6);
			alpha = cover;
		}
	}
	return float4(col, alpha);
}

PSOut PSMain(VSOut i)
{
	float t, sq;
	bool hit = HitSphere(i, pc, t, sq);
	PSOut o;
	if (dbg.x > 0.5) {
		// a yellow frame around the area the picture was rendered for, on top of everything
		float pf = max(dot(i.dir, picFwd.xyz), 0.05);
		float px = dot(i.dir, picRight.xyz) / pf, py = dot(i.dir, picUp.xyz) / pf;
		float w = 0.0015 * (frustum.y - frustum.x);
		bool inOuter = px > dbgRect.x - w && px < dbgRect.y + w && py > dbgRect.z - w && py < dbgRect.w + w;
		bool inInner = px > dbgRect.x + w && px < dbgRect.y - w && py > dbgRect.z + w && py < dbgRect.w - w;
		if (inOuter && !inInner) {
			o.c = float4(3.0, 3.0, 0.0, 1.0);
			o.depth = 0.0;
			return o;
		}
	}
	if (!hit) discard;
	o.c = BallColour(i, pc, rim, t, sq);
	o.depth = DepthOf(t);
	return o;
}
)HLSL";

		struct CB
		{
			float camPos[4], camFwd[4], camUp[4], camRight[4], frustum[4], depthP[4], pc[4], pn[4], rim[4], dbgRect[4], dbg[4], shim[4], shimT[4];
			float picFwd[4], picUp[4], picRight[4];  // the camera the picture was made for (one frame old when alternating)
			float sunL[4];                           // the real sun's glint: direction (xyz), strength (w)
		};

		ComPtr<ID3D11VertexShader>      g_vs;
		ComPtr<ID3D11PixelShader>       g_ps;
		ComPtr<ID3D11Buffer>            g_cb;
		ComPtr<ID3D11BlendState>        g_blend;
		ComPtr<ID3D11RasterizerState>   g_rs;
		ComPtr<ID3D11DepthStencilState> g_dss;
		ComPtr<ID3D11SamplerState>      g_samp;
		bool                            g_ready{ false }, g_failed{ false };

		bool InitOverlay(ID3D11Device* a_dev)
		{
			auto compile = [](const char* a_entry, const char* a_target, ComPtr<ID3DBlob>& a_out) {
				ComPtr<ID3DBlob> err;
				if (FAILED(D3DCompile(kHlsl, std::strlen(kHlsl), "portal_view", nullptr, nullptr, a_entry, a_target, D3DCOMPILE_OPTIMIZATION_LEVEL2, 0, &a_out, &err))) {
					logger::error("[view] shader {} failed: {}", a_entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
					return false;
				}
				return true;
			};
			ComPtr<ID3DBlob> vsb, psb;
			if (!compile("VSMain", "vs_5_0", vsb) || !compile("PSMain", "ps_5_0", psb)) {
				return false;
			}
			if (FAILED(a_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs)) ||
				FAILED(a_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps))) {
				return false;
			}
			D3D11_BUFFER_DESC bd{};
			bd.ByteWidth = sizeof(CB);
			bd.Usage = D3D11_USAGE_DYNAMIC;
			bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			if (FAILED(a_dev->CreateBuffer(&bd, nullptr, &g_cb))) {
				return false;
			}
			D3D11_BLEND_DESC bl{};
			bl.RenderTarget[0].BlendEnable = TRUE;
			bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
			bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
			bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
			bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
			if (FAILED(a_dev->CreateBlendState(&bl, &g_blend))) {
				return false;
			}
			D3D11_RASTERIZER_DESC rs{};
			rs.FillMode = D3D11_FILL_SOLID;
			rs.CullMode = D3D11_CULL_NONE;
			rs.DepthClipEnable = FALSE;
			if (FAILED(a_dev->CreateRasterizerState(&rs, &g_rs))) {
				return false;
			}
			D3D11_DEPTH_STENCIL_DESC ds{};
			ds.DepthEnable = TRUE;
			ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
			ds.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			if (FAILED(a_dev->CreateDepthStencilState(&ds, &g_dss))) {
				return false;
			}
			D3D11_SAMPLER_DESC sd{};
			sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
			sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			sd.MaxLOD = D3D11_FLOAT32_MAX;
			if (FAILED(a_dev->CreateSamplerState(&sd, &g_samp))) {
				return false;
			}
			logger::info("[view] overlay shaders and states created");
			return true;
		}

		template <class T>
		void Rel(T*& p)
		{
			if (p) {
				p->Release();
				p = nullptr;
			}
		}

		// ---- fog in the picture (2026-12-02) ----
		// The engine fogs its opaque world AFTER drawing it, in the image-space SAO composite (ISSAOCompositeFog): a
		// full-screen pass that turns each pixel's depth into a distance. Opaque draws run with FrameParams.z = 0 (frame
		// constants id 77258: z = flags bit 4; only the blended list at accumulator +0xA8 gets bit 4, in id 106584), so
		// they carry no fog of their own. That pass never runs on a picture, so a picture had NO fog: an overcast day
		// looked crisp and sunny through a portal (ScreenShot251/252; `tfog` made the real view match it). This repeats
		// the composite on the picture with the engine's own fog values. id 107320 builds them from the fog property that
		// id 105637 returns for the byte at id 390982: FogParam = (near/(far-near), 1/(far-near), power +0x84, clamp
		// +0x88), near colour +0x38, far colour +0x44, distances +0x50/+0x54, fade = the float at id 390973 (FogNearColor.w).
		// Formula as in Community Shaders' ISSAOComposite.hlsl (vanilla fog path). The ball itself is fogged by the
		// engine's real composite at your distance from it (it writes its surface depth), so the two add up.
		constexpr std::uint64_t kIdGetFogProperty = 105637;
		constexpr std::uint64_t kIdFogPropertyIndex = 390982;
		constexpr std::uint64_t kIdFogFade = 390973;
		using GetFogProperty_t = std::uint8_t* (*)(std::uint32_t);

		constexpr const char* kFogHlsl = R"HLSL(
cbuffer FogCB : register(b0)
{
	float4 fogParam;  // near/(far-near), 1/(far-near), power, clamp
	float4 nearCol;   // w: fade
	float4 farCol;
	float4 zp;        // x: the picture's near plane, y: far/(far - that near), z, w: the real view's near and far
};
Texture2D<float> depthTex : register(t0);

float4 VSFog(uint id : SV_VertexID) : SV_Position
{
	float2 uv = float2(id & 1, id >> 1);
	return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float4 PSFog(float4 pos : SV_Position) : SV_Target
{
	float d = depthTex.Load(int3(pos.xy, 0));
	if (d >= 0.9999995) {
		discard;  // sky: the engine does not fog it either
	}
	float zv = zp.x / max(1.0 - d / zp.y, 1e-6);         // straight-ahead distance from the picture's camera
	float nM = zp.z, fM = zp.w;
	float dM = fM / (fM - nM) * (1.0 - nM / zv);         // that distance as the real view's depth value
	float dist = (2 * nM * fM) / ((fM + nM) - (2 * (1.01 * dM - 0.01) - 1) * (fM - nM));  // the composite's own conversion
	float f = min(fogParam.w, pow(saturate(dist * fogParam.y - fogParam.x), fogParam.z));
	float3 c = lerp(nearCol.xyz, farCol.xyz, f);
	return float4(nearCol.w * f * c, nearCol.w * (1 - f));  // blend ONE, SRC_ALPHA: fade * lerp(picture, c, f)
}
)HLSL";

		struct FogCB
		{
			float fogParam[4], nearCol[4], farCol[4], zp[4];
		};
		ComPtr<ID3D11VertexShader>      g_fogVs;
		ComPtr<ID3D11PixelShader>       g_fogPs;
		ComPtr<ID3D11Buffer>            g_fogCb;
		ComPtr<ID3D11BlendState>        g_fogBlend;
		ComPtr<ID3D11DepthStencilState> g_fogDss;
		ComPtr<ID3D11RasterizerState>   g_fogRs;
		int                             g_fogState{ 0 };  // 0 not tried, 1 ready, -1 failed (off for the session)

		bool InitFog(ID3D11Device* a_dev)
		{
			auto compile = [](const char* a_entry, const char* a_target, ComPtr<ID3DBlob>& a_out) {
				ComPtr<ID3DBlob> err;
				if (FAILED(D3DCompile(kFogHlsl, std::strlen(kFogHlsl), "portal_fog", nullptr, nullptr, a_entry, a_target, D3DCOMPILE_OPTIMIZATION_LEVEL2, 0, &a_out, &err))) {
					logger::error("[view] fog shader {} failed: {}", a_entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
					return false;
				}
				return true;
			};
			ComPtr<ID3DBlob> vsb, psb;
			if (!compile("VSFog", "vs_5_0", vsb) || !compile("PSFog", "ps_5_0", psb) ||
				FAILED(a_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_fogVs)) ||
				FAILED(a_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_fogPs))) {
				return false;
			}
			D3D11_BUFFER_DESC bd{};
			bd.ByteWidth = sizeof(FogCB);
			bd.Usage = D3D11_USAGE_DYNAMIC;
			bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			D3D11_BLEND_DESC bl{};
			bl.RenderTarget[0].BlendEnable = TRUE;
			bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
			bl.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_ALPHA;
			bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
			bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
			bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
			D3D11_DEPTH_STENCIL_DESC ds{};  // no depth test, no writes
			D3D11_RASTERIZER_DESC    rs{};
			rs.FillMode = D3D11_FILL_SOLID;
			rs.CullMode = D3D11_CULL_NONE;
			if (FAILED(a_dev->CreateBuffer(&bd, nullptr, &g_fogCb)) || FAILED(a_dev->CreateBlendState(&bl, &g_fogBlend)) ||
				FAILED(a_dev->CreateDepthStencilState(&ds, &g_fogDss)) || FAILED(a_dev->CreateRasterizerState(&rs, &g_fogRs))) {
				return false;
			}
			logger::info("[view] picture fog shaders and states created");
			return true;
		}

		// Runs inside a pass, right after the picture is drawn: the picture's colour is in the main HDR target and its
		// depth in the main depth target. a_picNear: the picture's near plane (the pushed-out one when clipped).
		void FogPicture(float a_picNear, float a_mainNear, float a_mainFar)
		{
			if (g_fogState < 0) {
				return;
			}
			auto* dev = Device();
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!dev || !rd) {
				return;
			}
			// the engine's fog values, as id 107320 reads them
			auto* fog = reinterpret_cast<GetFogProperty_t>(REL::ID(Id(kIdGetFogProperty)).address())(*reinterpret_cast<std::uint8_t*>(REL::ID(Id(kIdFogPropertyIndex)).address()));
			if (!fog) {
				return;
			}
			auto        fl = [fog](std::uint32_t a_off) { return *reinterpret_cast<const float*>(fog + a_off); };
			const float nearD = fl(0x50), farD = fl(0x54);
			if ((nearD == 0.0f && farD == 0.0f) || farD <= nearD || a_mainFar <= a_mainNear || a_picNear <= 0.0f || a_mainFar <= a_picNear) {
				return;  // no fog (the engine's own test), or a camera we can't read depth for
			}
			const float fade = *reinterpret_cast<const float*>(REL::ID(Id(kIdFogFade)).address());
			FogCB       c{};
			const float inv = 1.0f / (farD - nearD);
			const float fp[4] = { nearD * inv, inv, fl(0x84), fl(0x88) };
			const float nc[4] = { fl(0x38), fl(0x3C), fl(0x40), fade };
			const float fc[4] = { fl(0x44), fl(0x48), fl(0x4C), 0.0f };
			const float zp[4] = { a_picNear, a_mainFar / (a_mainFar - a_picNear), a_mainNear, a_mainFar };
			std::memcpy(c.fogParam, fp, sizeof(fp));
			std::memcpy(c.nearCol, nc, sizeof(nc));
			std::memcpy(c.farCol, fc, sizeof(fc));
			std::memcpy(c.zp, zp, sizeof(zp));
			if (Settings::Get().seeThroughDebug) {
				static std::chrono::steady_clock::time_point last;
				if (const auto now = std::chrono::steady_clock::now(); now - last > std::chrono::seconds(5)) {
					last = now;
					logger::info("[view-fog] near {:.0f} far {:.0f} power {:.3f} clamp {:.3f} fade {:.3f} nearCol ({:.3f}, {:.3f}, {:.3f}) farCol ({:.3f}, {:.3f}, {:.3f}); "
								 "picture near {:.1f}, view near {:.1f} far {:.0f}",
						nearD, farD, fp[2], fp[3], fade, nc[0], nc[1], nc[2], fc[0], fc[1], fc[2], a_picNear, a_mainNear, a_mainFar);
				}
			}

			auto* rtv = reinterpret_cast<ID3D11RenderTargetView*>(rd->renderTargets[kMainRT].RTV);
			auto* depthSrv = reinterpret_cast<ID3D11ShaderResourceView*>(
				RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData().depthStencils[kMainDepth].depthSRV);
			if (!rtv || !depthSrv) {
				return;
			}
			if (g_fogState == 0) {
				g_fogState = InitFog(dev) ? 1 : -1;
				if (g_fogState < 0) {
					return;
				}
			}
			ComPtr<ID3D11DeviceContext> ctx;
			dev->GetImmediateContext(&ctx);
			ComPtr<ID3D11Resource> rtRes;
			rtv->GetResource(&rtRes);
			ComPtr<ID3D11Texture2D> rtTex;
			if (FAILED(rtRes.As(&rtTex))) {
				return;
			}
			D3D11_TEXTURE2D_DESC rtDesc{};
			rtTex->GetDesc(&rtDesc);

			// save what the engine had bound
			ID3D11RenderTargetView* oldRTV[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
			ID3D11DepthStencilView* oldDSV = nullptr;
			ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTV, &oldDSV);
			UINT           nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
			D3D11_VIEWPORT oldVP[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
			ctx->RSGetViewports(&nvp, oldVP);
			ID3D11RasterizerState* oldRS = nullptr;
			ctx->RSGetState(&oldRS);
			ID3D11BlendState* oldBS = nullptr;
			FLOAT             oldBF[4];
			UINT              oldSM = 0;
			ctx->OMGetBlendState(&oldBS, oldBF, &oldSM);
			ID3D11DepthStencilState* oldDS = nullptr;
			UINT                     oldRef = 0;
			ctx->OMGetDepthStencilState(&oldDS, &oldRef);
			ID3D11VertexShader*   oldVS = nullptr;
			ID3D11PixelShader*    oldPS = nullptr;
			ID3D11GeometryShader* oldGS = nullptr;
			ctx->VSGetShader(&oldVS, nullptr, nullptr);
			ctx->PSGetShader(&oldPS, nullptr, nullptr);
			ctx->GSGetShader(&oldGS, nullptr, nullptr);
			ID3D11InputLayout*       oldIL = nullptr;
			D3D11_PRIMITIVE_TOPOLOGY oldTopo{};
			ctx->IAGetInputLayout(&oldIL);
			ctx->IAGetPrimitiveTopology(&oldTopo);
			ID3D11Buffer* oldPCB = nullptr;
			ctx->PSGetConstantBuffers(0, 1, &oldPCB);
			ID3D11ShaderResourceView* oldSRV = nullptr;
			ctx->PSGetShaderResources(0, 1, &oldSRV);

			D3D11_MAPPED_SUBRESOURCE m{};
			if (SUCCEEDED(ctx->Map(g_fogCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
				std::memcpy(m.pData, &c, sizeof(c));
				ctx->Unmap(g_fogCb.Get(), 0);
				ctx->OMSetRenderTargets(1, &rtv, nullptr);  // the depth is read, so it must not be bound for writing
				D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(rtDesc.Width), static_cast<float>(rtDesc.Height), 0.0f, 1.0f };
				ctx->RSSetViewports(1, &vp);
				ctx->RSSetState(g_fogRs.Get());
				const FLOAT bf[4] = { 0, 0, 0, 0 };
				ctx->OMSetBlendState(g_fogBlend.Get(), bf, 0xFFFFFFFF);
				ctx->OMSetDepthStencilState(g_fogDss.Get(), 0);
				ctx->IASetInputLayout(nullptr);
				ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
				ctx->VSSetShader(g_fogVs.Get(), nullptr, 0);
				ctx->GSSetShader(nullptr, nullptr, 0);
				ctx->PSSetShader(g_fogPs.Get(), nullptr, 0);
				ID3D11Buffer* cb = g_fogCb.Get();
				ctx->PSSetConstantBuffers(0, 1, &cb);
				ctx->PSSetShaderResources(0, 1, &depthSrv);
				ctx->Draw(4, 0);
				ID3D11ShaderResourceView* nullSRV = nullptr;
				ctx->PSSetShaderResources(0, 1, &nullSRV);
			}

			// restore
			ctx->PSSetShaderResources(0, 1, &oldSRV);
			ctx->PSSetConstantBuffers(0, 1, &oldPCB);
			ctx->IASetInputLayout(oldIL);
			ctx->IASetPrimitiveTopology(oldTopo);
			ctx->VSSetShader(oldVS, nullptr, 0);
			ctx->PSSetShader(oldPS, nullptr, 0);
			ctx->GSSetShader(oldGS, nullptr, 0);
			ctx->OMSetDepthStencilState(oldDS, oldRef);
			ctx->OMSetBlendState(oldBS, oldBF, oldSM);
			ctx->RSSetState(oldRS);
			ctx->RSSetViewports(nvp, oldVP);
			ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTV, oldDSV);
			for (auto*& r : oldRTV) {
				Rel(r);
			}
			Rel(oldDSV);
			Rel(oldRS);
			Rel(oldBS);
			Rel(oldDS);
			Rel(oldVS);
			Rel(oldPS);
			Rel(oldGS);
			Rel(oldIL);
			Rel(oldPCB);
			Rel(oldSRV);
		}

		// After the real world pass: a disc of the stored picture at each sphere that has one, depth-tested
		// against the real depth buffer so anything in front of the sphere still hides it.
		void DrawBalls(const CamInfo& cam, const BallDraw* a_balls, int a_count)
		{
			if (g_failed) {
				return;
			}
			auto* dev = Device();
			auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!dev || !rd) {
				return;
			}
			auto* rtv = reinterpret_cast<ID3D11RenderTargetView*>(rd->renderTargets[kMainRT].RTV);
			auto* dsData = &RE::BSGraphics::Renderer::GetSingleton()->GetDepthStencilData().depthStencils[kMainDepth];
			auto* dsvMain = reinterpret_cast<ID3D11DepthStencilView*>(dsData->views[0]);
			if (!rtv || !dsvMain) {
				return;
			}
			if (!g_ready) {
				g_ready = InitOverlay(dev);
				if (!g_ready) {
					g_failed = true;
					return;
				}
			}
			ComPtr<ID3D11DeviceContext> ctx;
			dev->GetImmediateContext(&ctx);
			ComPtr<ID3D11Resource> rtRes;
			rtv->GetResource(&rtRes);
			ComPtr<ID3D11Texture2D> rtTex;
			if (FAILED(rtRes.As(&rtTex))) {
				return;
			}
			D3D11_TEXTURE2D_DESC rtDesc{};
			rtTex->GetDesc(&rtDesc);

			// save what the engine had bound
			ID3D11RenderTargetView* oldRTV[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
			ID3D11DepthStencilView* oldDSV = nullptr;
			ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTV, &oldDSV);
			UINT           nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
			D3D11_VIEWPORT oldVP[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
			ctx->RSGetViewports(&nvp, oldVP);
			ID3D11RasterizerState* oldRS = nullptr;
			ctx->RSGetState(&oldRS);
			ID3D11BlendState* oldBS = nullptr;
			FLOAT             oldBF[4];
			UINT              oldSM = 0;
			ctx->OMGetBlendState(&oldBS, oldBF, &oldSM);
			ID3D11DepthStencilState* oldDS = nullptr;
			UINT                     oldRef = 0;
			ctx->OMGetDepthStencilState(&oldDS, &oldRef);
			ID3D11VertexShader*   oldVS = nullptr;
			ID3D11PixelShader*    oldPS = nullptr;
			ID3D11GeometryShader* oldGS = nullptr;
			ctx->VSGetShader(&oldVS, nullptr, nullptr);
			ctx->PSGetShader(&oldPS, nullptr, nullptr);
			ctx->GSGetShader(&oldGS, nullptr, nullptr);
			ID3D11InputLayout*       oldIL = nullptr;
			D3D11_PRIMITIVE_TOPOLOGY oldTopo{};
			ctx->IAGetInputLayout(&oldIL);
			ctx->IAGetPrimitiveTopology(&oldTopo);
			ID3D11Buffer* oldVCB = nullptr;
			ID3D11Buffer* oldPCB = nullptr;
			ctx->VSGetConstantBuffers(0, 1, &oldVCB);
			ctx->PSGetConstantBuffers(0, 1, &oldPCB);
			ID3D11ShaderResourceView* oldSRV = nullptr;
			ctx->PSGetShaderResources(0, 1, &oldSRV);
			ID3D11SamplerState* oldSamp = nullptr;
			ctx->PSGetSamplers(0, 1, &oldSamp);
			ID3D11SamplerState* samp = g_samp.Get();
			ctx->PSSetSamplers(0, 1, &samp);

			// draw
			ctx->OMSetRenderTargets(1, &rtv, dsvMain);
			D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(rtDesc.Width), static_cast<float>(rtDesc.Height), 0.0f, 1.0f };
			ctx->RSSetViewports(1, &vp);
			ctx->RSSetState(g_rs.Get());
			const FLOAT bf[4] = { 0, 0, 0, 0 };
			ctx->OMSetBlendState(g_blend.Get(), bf, 0xFFFFFFFF);
			ctx->OMSetDepthStencilState(g_dss.Get(), 0);
			ctx->IASetInputLayout(nullptr);
			ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
			ctx->VSSetShader(g_vs.Get(), nullptr, 0);
			ctx->GSSetShader(nullptr, nullptr, 0);
			ctx->PSSetShader(g_ps.Get(), nullptr, 0);
			ID3D11Buffer* cb = g_cb.Get();
			ctx->VSSetConstantBuffers(0, 1, &cb);
			ctx->PSSetConstantBuffers(0, 1, &cb);

			for (int k = 0; k < a_count; ++k) {
				const BallDraw& ball = a_balls[k];
				CB           c{};
				auto         put = [](float* a_dst, const Vec3& a_v, float a_w) {
                    a_dst[0] = a_v.x;
                    a_dst[1] = a_v.y;
                    a_dst[2] = a_v.z;
                    a_dst[3] = a_w;
				};
				put(c.camPos, cam.pos, 0.0f);
				put(c.camFwd, cam.fwd, 0.0f);
				put(c.camUp, cam.up, 0.0f);
				put(c.camRight, cam.right, 0.0f);
				put(c.picFwd, ball.picBasis ? ball.picFwd : cam.fwd, 0.0f);
				put(c.picUp, ball.picBasis ? ball.picUp : cam.up, 0.0f);
				put(c.picRight, ball.picBasis ? ball.picRight : cam.right, 0.0f);
				c.frustum[0] = cam.tl;
				c.frustum[1] = cam.tr;
				c.frustum[2] = cam.tb;
				c.frustum[3] = cam.tt;
				c.depthP[0] = cam.nearD;
				c.depthP[1] = cam.farD;
				put(c.pc, ball.center, ball.radius);
				put(c.pn, { Settings::Get().seeThroughBend, ball.gain, ball.rimScale }, ball.clampMax);
				put(c.rim, ball.rim, 0.0f);
				std::memcpy(c.dbgRect, ball.dbgRect, sizeof(c.dbgRect));
				c.dbg[0] = ball.dbg ? 1.0f : 0.0f;
				{
					const auto& st = Settings::Get();
					static const auto t0 = std::chrono::steady_clock::now();
					// wrapped hourly: sines of large floats lose precision (one small jump an hour)
					const float secs = std::fmod(std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count(), 3600.0f);
					c.shim[0] = st.shimmerStrength;
					c.shim[1] = st.shimmerSize;
					c.shim[2] = st.shimmerClearCentre;
					c.shim[3] = st.shimmerFringe;
					c.shimT[0] = secs * st.shimmerSpeed;
					c.shimT[1] = st.seeThroughGlint;
					Vec3        sunDir{ 0.0f, 0.0f, 1.0f };
					const float sunStrength = SunGlint(sunDir);
					put(c.sunL, sunDir, sunStrength);
				}
				D3D11_MAPPED_SUBRESOURCE m{};
				if (FAILED(ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
					continue;
				}
				std::memcpy(m.pData, &c, sizeof(c));
				ctx->Unmap(g_cb.Get(), 0);
				ID3D11ShaderResourceView* srv = ball.srv;
				ctx->PSSetShaderResources(0, 1, &srv);
				ctx->Draw(4, 0);
			}

			// restore
			ID3D11ShaderResourceView* nullSRV = nullptr;
			ctx->PSSetShaderResources(0, 1, &nullSRV);
			ctx->PSSetShaderResources(0, 1, &oldSRV);
			ctx->PSSetSamplers(0, 1, &oldSamp);
			ctx->VSSetConstantBuffers(0, 1, &oldVCB);
			ctx->PSSetConstantBuffers(0, 1, &oldPCB);
			ctx->IASetInputLayout(oldIL);
			ctx->IASetPrimitiveTopology(oldTopo);
			ctx->VSSetShader(oldVS, nullptr, 0);
			ctx->PSSetShader(oldPS, nullptr, 0);
			ctx->GSSetShader(oldGS, nullptr, 0);
			ctx->OMSetDepthStencilState(oldDS, oldRef);
			ctx->OMSetBlendState(oldBS, oldBF, oldSM);
			ctx->RSSetState(oldRS);
			ctx->RSSetViewports(nvp, oldVP);
			ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTV, oldDSV);
			for (auto*& r : oldRTV) {
				Rel(r);
			}
			Rel(oldDSV);
			Rel(oldRS);
			Rel(oldBS);
			Rel(oldDS);
			Rel(oldVS);
			Rel(oldPS);
			Rel(oldGS);
			Rel(oldIL);
			Rel(oldVCB);
			Rel(oldPCB);
			Rel(oldSRV);
			Rel(oldSamp);
		}

		// After the real world pass: each ball that has a picture. Then the finished frame is kept for the tunnel.
		void DrawOverlay()
		{
			if (!g_valid[0] && !g_valid[1]) {
				return;
			}
			CamInfo cam;
			if (!ReadCamera(cam)) {
				return;
			}
			auto&       portals = Portals::Get();
			const float radius = Settings::Get().SphereRadiusUnits();
			BallDraw    balls[2];
			int         n = 0;
			for (int i = 0; i < 2; ++i) {
				if (g_valid[i]) {
					BallDraw& ball = balls[n++];
					ball = { portals.GetPlaced(static_cast<Color>(i)).center, radius, g_srv[i].Get(), RimColour(i) };
					ball.picBasis = true;
					ball.picFwd = g_picCam[i][0];
					ball.picUp = g_picCam[i][1];
					ball.picRight = g_picCam[i][2];
					if (Settings::Get().seeThroughDebug) {
						ball.dbg = true;
						std::memcpy(ball.dbgRect, g_rect[i], sizeof(ball.dbgRect));
					}
				}
			}
			DrawBalls(cam, balls, n);
			DumpTargets("overlay");
			if (Settings::Get().seeThroughTunnel && g_prevTex) {
				if (auto* rd = RE::BSGraphics::Renderer::GetRendererDataSingleton(); rd && rd->renderTargets[kMainRT].texture) {
					ComPtr<ID3D11DeviceContext> ctx;
					Device()->GetImmediateContext(&ctx);
					ctx->CopyResource(g_prevTex.Get(), reinterpret_cast<ID3D11Texture2D*>(rd->renderTargets[kMainRT].texture));
					g_prevValid = true;
				}
			}
		}

		// The engine stops animating an actor the main camera cannot see: its cull sets kNotVisible on the
		// actor's root, the next update skips it, and an NPC seen only through a ball slides along frozen. After
		// the engine's frame, clear that flag on the actors near the spheres, so the next update still animates them.
		// Only while a ball was drawn this frame, and only for actors that have the flag set.
		void KeepActorsAnimated()
		{
			if (!g_valid[0] && !g_valid[1]) {
				return;
			}
			auto* lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return;
			}
			Vec3 centres[2];
			int  n = 0;
			for (int i = 0; i < 2; ++i) {
				if (const auto p = Portals::Get().GetPlaced(static_cast<Color>(i)); p.active) {
					centres[n++] = p.center;
				}
			}
			// every actor the engine animates at all (high process), wherever it stands: the sphere it is near may
			// be far from the player
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor || actor->IsPlayerRef() || actor->IsDisabled()) {
					continue;
				}
				auto* root = actor->Get3D();
				if (!root || !root->flags.any(RE::NiAVObject::Flag::kNotVisible)) {
					continue;
				}
				const Vec3 q = ToVec(actor->GetPosition());
				for (int i = 0; i < n; ++i) {
					if (portal::Length(q - centres[i]) < kAnimRadius) {
						root->flags.reset(RE::NiAVObject::Flag::kNotVisible);
						root->flags.set(RE::NiAVObject::Flag::kAccumulated);
						break;
					}
				}
			}
		}

		// ---- timing (SeeThroughDebug) ----
		// What the pictures cost, by how many balls got one that frame: the whole frame's time (which a framerate
		// cap hides), the passes' CPU time, and their GPU time (timestamp queries, one set in flight at a time).
		struct PerfBucket
		{
			double frameMs{ 0.0 }, cpuMs{ 0.0 }, gpuMs{ 0.0 };
			int    frames{ 0 }, cpuSamples{ 0 }, gpuSamples{ 0 };
		};
		PerfBucket                            g_perf[3];
		std::chrono::steady_clock::time_point g_perfLastFrame, g_perfLastLog, g_perfCpuStart;
		int                                   g_perfPrevBalls{ -1 };
		ComPtr<ID3D11Query>                   g_qDisjoint, g_qStart, g_qEnd;
		bool                                  g_qPending{ false }, g_qOpen{ false };
		int                                   g_qBalls{ 0 };

		void PerfBefore()
		{
			const auto now = std::chrono::steady_clock::now();
			if (g_perfPrevBalls >= 0) {
				g_perf[g_perfPrevBalls].frameMs += std::chrono::duration<double, std::milli>(now - g_perfLastFrame).count();
				++g_perf[g_perfPrevBalls].frames;
			} else {
				g_perfLastLog = now;
			}
			g_perfLastFrame = now;
			if (auto* dev = Device()) {
				ComPtr<ID3D11DeviceContext> ctx;
				dev->GetImmediateContext(&ctx);
				if (!g_qDisjoint) {
					D3D11_QUERY_DESC qd{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
					dev->CreateQuery(&qd, &g_qDisjoint);
					qd.Query = D3D11_QUERY_TIMESTAMP;
					dev->CreateQuery(&qd, &g_qStart);
					dev->CreateQuery(&qd, &g_qEnd);
				}
				if (g_qDisjoint && g_qStart && g_qEnd) {
					if (g_qPending) {
						D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
						UINT64                              t0 = 0, t1 = 0;
						if (ctx->GetData(g_qDisjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
							ctx->GetData(g_qStart.Get(), &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
							ctx->GetData(g_qEnd.Get(), &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
							g_qPending = false;
							if (!dj.Disjoint && dj.Frequency && t1 >= t0) {
								g_perf[g_qBalls].gpuMs += static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(dj.Frequency);
								++g_perf[g_qBalls].gpuSamples;
							}
						}
					}
					if (!g_qPending) {
						ctx->Begin(g_qDisjoint.Get());
						ctx->End(g_qStart.Get());
						g_qOpen = true;
					}
				}
			}
			g_perfCpuStart = std::chrono::steady_clock::now();
		}

		void PerfAfter()
		{
			const auto now = std::chrono::steady_clock::now();
			const int  balls = (g_valid[0] ? 1 : 0) + (g_valid[1] ? 1 : 0);
			g_perf[balls].cpuMs += std::chrono::duration<double, std::milli>(now - g_perfCpuStart).count();
			++g_perf[balls].cpuSamples;
			if (g_qOpen) {
				ComPtr<ID3D11DeviceContext> ctx;
				Device()->GetImmediateContext(&ctx);
				ctx->End(g_qEnd.Get());
				ctx->End(g_qDisjoint.Get());
				g_qOpen = false;
				g_qPending = true;
				g_qBalls = balls;
			}
			g_perfPrevBalls = balls;
			if (now - g_perfLastLog > std::chrono::seconds(5)) {
				g_perfLastLog = now;
				for (int i = 0; i < 3; ++i) {
					PerfBucket& b = g_perf[i];
					if (b.frames > 0) {
						const double frame = b.frameMs / b.frames;
						logger::info("[view-perf] {} ball(s) with a picture: {} frames, {:.2f} ms a frame ({:.0f} fps); the passes took CPU {:.2f} ms, GPU {:.2f} ms ({} samples)", i, b.frames, frame,
							frame > 0.0 ? 1000.0 / frame : 0.0, b.cpuSamples ? b.cpuMs / b.cpuSamples : 0.0, b.gpuSamples ? b.gpuMs / b.gpuSamples : 0.0, b.gpuSamples);
					}
					b = PerfBucket{};
				}
			}
		}

		// ---- hook bodies ----
		// The pass runs before the engine's own frame function, so nothing of the virtual view leaks into
		// the real view (the targets are cleared again afterwards).
		std::uint64_t Hook_Frame(std::uint64_t a1, std::uint64_t a2, std::uint64_t a3, std::uint64_t a4)
		{
			const bool perf = Settings::Get().seeThroughDebug && !g_disabled;
			if (perf) {
				PerfBefore();
			} else {
				g_perfPrevBalls = -1;
			}
			RenderViews();
			if (perf) {
				PerfAfter();
			}
			const auto r = g_origFrame(a1, a2, a3, a4);
			KeepActorsAnimated();
			return r;
		}

		void Hook_RenderWorld(bool a_flag)
		{
			g_origRenderWorld(a_flag);
			DrawOverlay();
		}
	}

	bool CommunityShadersLoaded() { return DetectCommunityShaders(); }

	bool Install()
	{
		if (!Settings::Get().seeThrough) {
			logger::info("[view] see-through portals are off (SeeThrough = false)");
			return false;
		}
		// Every engine ID here is in the AE (1.6+) numbering and goes through Id(), which gives the 1.5.97 one there
		// (2026-12-08); the hooks' prologue checks refuse functions that changed. docs/VERSIONS.md.
		if (const auto st = MH_Initialize(); st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
			logger::error("[view] MH_Initialize failed: {}", MH_StatusToString(st));
			Failed();
			return false;
		}
		// Cull-bug test tools: only with CullTests = true in PortalSpheres_Test.ini (see g_cullTestsOn). AE only: their
		// capture reads ids that have no 1.5.97 mapping (390886, 414842, 414845), and a missing id stops the game.
		g_cullTestsOn = ReadCullTestSwitch();
		if (g_cullTestsOn && !REL::Module::IsAE()) {
			logger::warn("[view] CullTests is set, but the cull test tools are AE only; off on {}", REL::Module::get().version().string());
			g_cullTestsOn = false;
		}
		// Check EVERY required hook before touching any (2026-12-10): a log then names every mod that got there
		// first, not only the first clash, and a refused set leaves no hook of ours behind (the optional ones
		// used to stay in place).
		if (ReadTestSwitch("SimulateForeignBuildHook")) {
			if (const auto id = Id(kBuild.id); id != 0) {
				SimulateForeignHook(REL::ID(id).address(), kBuild.prologue);
			}
		}
		const auto build = CheckHook(kBuild);
		const auto renderWorld = CheckHook(kRenderWorld);
		const auto frame = CheckHook(kFrame);
		// TEST ONLY (2026-12-10): ForceSeeThroughFail = true in PortalSpheres_Test.ini takes the refused path below with
		// the real hooks free, so the message box and the log can be checked on every game version without a clashing mod.
		const bool forced = ReadTestSwitch("ForceSeeThroughFail");
		if (forced) {
			logger::warn("[view] TEST: ForceSeeThroughFail is set in PortalSpheres_Test.ini: acting as if the hooks were refused");
		}
		if (forced || !build || !renderWorld || !frame) {
			g_disabled = true;
			g_cullTestsOn = false;
			logger::error("[view] {} of 3 engine hooks can't be installed on {} (see above); see-through portals are off, and none of their hooks was installed",
				(build ? 0 : 1) + (renderWorld ? 0 : 1) + (frame ? 0 : 1), REL::Module::get().version().string());
			Failed();
			return false;
		}
		if (g_cullTestsOn) {
			logger::warn("[view] CULL TESTS ON (PortalSpheres_Test.ini): Home cycles the test modes, Print Screen writes a capture to {}", g_dumpDir);
			const auto at = CheckHook(kNodeOnVisible);
			if (!at || !ApplyHook(kNodeOnVisible, at, reinterpret_cast<void*>(&Hook_NodeOnVisible), reinterpret_cast<void**>(&g_origNodeOnVisible))) {
				g_origNodeOnVisible = nullptr;  // the capture visit trace needs it (see Hook_NodeOnVisible)
			}
		} else {
			logger::info("[view] cull tests off");
		}
		// optional (water test only): it only acts while a pass has asked for the copies
		if (const auto at = CheckHook(kWaterStage);
			!at || !ApplyHook(kWaterStage, at, reinterpret_cast<void*>(&Hook_WaterStage), reinterpret_cast<void**>(&g_origWaterStage))) {
			g_origWaterStage = nullptr;
		}
		// the build hook first: it only acts while a virtual pass has the oblique plane armed; the frame hook last, so
		// nothing renders before the set is complete
		if (!ApplyHook(kBuild, build, reinterpret_cast<void*>(&Hook_Build), reinterpret_cast<void**>(&g_origBuild)) ||
			!ApplyHook(kRenderWorld, renderWorld, reinterpret_cast<void*>(&Hook_RenderWorld), reinterpret_cast<void**>(&g_origRenderWorld)) ||
			!ApplyHook(kFrame, frame, reinterpret_cast<void*>(&Hook_Frame), reinterpret_cast<void**>(&g_origFrame))) {
			g_disabled = true;  // a half-installed set must not run: take ours out again
			for (const auto at : g_applied) {
				MH_DisableHook(reinterpret_cast<void*>(at));
			}
			g_origNodeOnVisible = nullptr;
			g_origWaterStage = nullptr;
			g_cullTestsOn = false;
			logger::error("[view] not all engine hooks could be installed on {}; see-through portals are off ({} of ours taken out again)",
				REL::Module::get().version().string(), g_applied.size());
			g_applied.clear();
			Failed();
			return false;
		}
		logger::info("[view] see-through portals ready");
		return true;
	}

	void OnGameLoaded()
	{
		g_gameLoaded = true;
		TellPlayer();
		LogSimulation();
	}
}
