#include "Fx.h"

#include "Portals.h"
#include "Ray.h"
#include "Settings.h"

namespace ps::Fx
{
	using portal::Vec3;

	namespace
	{
		constexpr auto       kPluginFile = "PortalSpheres.esp"sv;
		// ACTI: blue, orange, purple (ghost) spheres; blue, orange, purple discs
		constexpr RE::FormID kBaseId[static_cast<int>(Kind::kCount)] = { 0x806, 0x807, 0x833, 0x834, 0x835, 0x836 };

		RE::TESBoundObject* g_base[static_cast<int>(Kind::kCount)]{};

		struct Live
		{
			RE::ObjectRefHandle ref;
			double              until;
		};
		std::vector<Live> g_live;
		double            g_realClock{ 0.0 };

		RE::TESBoundObject* Base(Kind a_kind) { return g_base[static_cast<int>(a_kind)]; }

		RE::TESObjectREFR* Spawn(Kind a_kind, const Vec3& a_center, float a_scale)
		{
			auto* base = Base(a_kind);
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!base || !player || !player->GetParentCell()) {
				return nullptr;
			}
			auto ref = player->PlaceObjectAtMe(base, false);
			if (!ref) {
				return nullptr;
			}
			const float scale = a_scale * Settings::Get().visualScale;
			ref->SetScale(scale);
			// Before its 3D loads, a plain SetPosition is enough (as Portals::Place does).
			ref->SetPosition(Ray::ToNi(a_center - Vec3{ 0.0f, 0.0f, Portals::kOrbHeight * scale }));
			return ref.get();
		}

		void Delete(RE::TESObjectREFR* a_ref)
		{
			if (a_ref) {
				a_ref->Disable();
				a_ref->SetDelete(true);
			}
		}
	}

	void LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		int found = 0;
		for (int i = 0; i < static_cast<int>(Kind::kCount); ++i) {
			auto* f = dh->LookupForm(kBaseId[i], kPluginFile);
			g_base[i] = f ? f->As<RE::TESBoundObject>() : nullptr;
			found += g_base[i] != nullptr;
		}
		logger::info("[fx] portal visuals: {} of {} found", found, static_cast<int>(Kind::kCount));
	}

	void MoveOrb(RE::TESObjectREFR* a_ref, const Vec3& a_center, float a_scale)
	{
		if (!a_ref) {
			return;
		}
		const auto pos = Ray::ToNi(a_center - Vec3{ 0.0f, 0.0f, Portals::kOrbHeight * a_scale });
		a_ref->SetPosition(pos);
		a_ref->Update3DPosition(true);
		if (auto* node = a_ref->Get3D()) {
			node->local.translate = pos;
			RE::NiUpdateData ud{};
			node->Update(ud);
		}
	}

	void KeepDrawn(RE::TESObjectREFR* a_ref)
	{
		static const RE::BSFixedString kShared{ "Portal Shared Geometry" };
		auto* node = a_ref ? a_ref->Get3D() : nullptr;
		auto* cell = a_ref ? a_ref->GetParentCell() : nullptr;
		if (!node || !cell || !cell->IsInteriorCell()) {
			return;
		}
		auto* data = cell->GetRuntimeData().loadedData;
		auto* root = data ? data->cell3D.get() : nullptr;
		auto* shared = root ? root->GetObjectByName(kShared) : nullptr;
		auto* target = shared ? shared->AsNode() : nullptr;
		auto* parent = node->parent;
		if (!target || !parent || parent == target) {
			return;
		}
		RE::NiPointer<RE::NiAVObject> keep{ node };  // alive between detach and attach
		parent->DetachChild(node);
		target->AttachChild(node, true);
		RE::NiUpdateData ud{};
		node->Update(ud);
		logger::info("[fx] {:08X}: 3D moved from room node '{}' to '{}' (always drawn)", a_ref->GetFormID(), parent->name.c_str(), kShared.c_str());
	}

	void Flash(Kind a_kind, const Vec3& a_center, float a_scale, float a_seconds)
	{
		if (auto* ref = Spawn(a_kind, a_center, a_scale)) {
			g_live.push_back({ ref->CreateRefHandle(), g_realClock + a_seconds });
		}
	}

	void OnFrame()
	{
		g_realClock += std::clamp(RE::BSTimer::GetSingleton()->realTimeDelta, 0.0f, 0.25f);
		std::erase_if(g_live, [](const Live& l) {
			if (g_realClock < l.until) {
				return false;
			}
			if (auto ref = l.ref.get()) {
				Delete(ref.get());
			}
			return true;
		});
	}

	void Clear() { g_live.clear(); }

	void Ghost::Show(Kind a_kind, const Vec3& a_center, float a_scale)
	{
		const float scale = a_scale * Settings::Get().visualScale;
		if (auto ref = _ref.get()) {
			MoveOrb(ref.get(), a_center, scale);
			return;
		}
		if (auto* ref = Spawn(a_kind, a_center, a_scale)) {
			_ref = ref->CreateRefHandle();
			_scale = scale;
		}
	}

	void Ghost::Conceal(const Vec3& a_below)
	{
		if (auto ref = _ref.get()) {
			MoveOrb(ref.get(), a_below - Vec3{ 0.0f, 0.0f, 20000.0f }, _scale);
		}
	}

	void Ghost::Hide()
	{
		if (auto ref = _ref.get()) {
			Delete(ref.get());
		}
		_ref = {};
	}
}
