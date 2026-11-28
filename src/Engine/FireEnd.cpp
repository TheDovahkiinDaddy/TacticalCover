#include "Engine/FireEnd.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <string>

#include "Config.h"
#include "Engine/AnimRecon.h"
#include "Engine/CoverPose.h"
#include "Engine/GraphEvents.h"
#include "Engine/Guard.h"
#include "Engine/Offsets.h"
#include "Log.h"

namespace Engine::FireEnd
{
	namespace
	{
		using Handler_t = bool (*)(void* a_this, RE::Actor* a_actor, const void* a_name);

		std::atomic<double> s_tPress{ -1.0 };
		std::atomic<double> s_tRelease{ -1.0 };
		std::atomic<bool>   s_pending{ false };
		std::atomic<bool>   s_pressNew{ false };   // a press the repeat rule has not looked at yet
		double              s_ownShot{ -1.0 };      // the plugin's own last FireSingleStart
		int                 s_repeats{ 0 };
		bool                s_checked{ false };
		bool                s_available{ false };
		bool                s_faulted{ false };
		int                 s_calls{ 0 };
		Handler_t           s_handler{ nullptr };
		const void*         s_emptyText{ nullptr };  // the mark's text argument: a BSFixedString with no entry (one null pointer), which the handler's first call reads and takes as "no text"

		void CheckAvailable()
		{
			s_checked = true;
			const auto addr = kWeaponFireEndHandlerId.address();
			std::array<std::uint8_t, kWeaponFireEndHandlerPrologue.size()> got{};
			if (SafeCopy(got.data(), reinterpret_cast<const void*>(addr), got.size()) != got.size()) {
				REX::ERROR("FIRE END: cannot read the first bytes of ID {}: not installed", kWeaponFireEndHandlerId.id());
				return;
			}
			std::string have;
			for (const auto b : got) {
				have += std::format("{:02X} ", b);
			}
			const bool same = got == kWeaponFireEndHandlerPrologue;
			REX::INFO("FIRE END: Address Library ID {}: first bytes {}: {}", kWeaponFireEndHandlerId.id(), have, same ? "the verified ones" : "NOT the verified bytes: nothing is installed");
			if (same) {
				s_handler = reinterpret_cast<Handler_t>(addr);
				s_available = true;
			}
		}
	}

	void NotePress(const double a_now)
	{
		s_tPress.store(a_now);
		s_pending.store(false);
		s_pressNew.store(true);
	}

	void NoteRelease(const double a_now)
	{
		s_tRelease.store(a_now);
		s_pending.store(true);
	}

	// 1.0.1: the tap the engine does not answer (REFERENCE 25: in the pose the engine sends no FireSingleStart until the cover FireSingle clip is over)
	void RepeatTick(const double a_now, const bool a_posed)
	{
		const auto& cfg = Config::Get();
		if (cfg.poseFireRepeat == 0 || !s_pressNew.load()) {
			return;
		}
		const double tp = s_tPress.load();
		if (!a_posed) {
			s_pressNew.store(false);
			return;
		}
		if (a_now < tp + static_cast<double>(cfg.poseFireRepeatWait)) {
			return;
		}
		s_pressNew.store(false);
		const auto ef = GraphEvents::GetEngineFire();
		if (!ef.hooked) {
			return;
		}
		if (ef.single >= tp - 0.01 || ef.automatic >= tp - 0.01) {
			return;  // the engine fired for this press itself
		}
		const double last = (std::max)(ef.single, s_ownShot);
		const bool   lastWasSingle = last > ef.automatic;
		const bool   reloading = ef.reload >= last || CoverPose::VarValue("bIsReloading") > 0.5;
		if (last < 0.0 || !lastWasSingle || reloading || a_now - last > static_cast<double>(cfg.poseFireRepeatWindow) || CoverPose::WeaponState() != 3) {
			COVER_DETAIL("FIRE REPEAT: the press {:.3f} s ago got no fire event from the engine; nothing sent (last single shot {:.3f} s ago, last was single {}, reloading {}, weapon state {})", a_now - tp, last < 0.0 ? -1.0 : a_now - last, lastWasSingle, reloading, CoverPose::WeaponState());
			return;
		}
		// 1.0.3 (fix103 fire_rate): a floor between shots, so a turbo button cannot fire faster than a person taps (the user's fastest tap 0.135 s)
		if (cfg.poseFireRepeatMinGap > 0.0f && a_now - last < static_cast<double>(cfg.poseFireRepeatMinGap)) {
			const double wait = last + static_cast<double>(cfg.poseFireRepeatMinGap) - a_now;
			if (wait <= 0.15) {
				s_pressNew.store(true);  // looked at again next tick: it fires when the gap is over
				return;
			}
			COVER_DETAIL("FIRE REPEAT: the press {:.3f} s ago is {:.3f} s after the last single shot, under the floor of {:.2f} s: dropped", a_now - tp, a_now - last, cfg.poseFireRepeatMinGap);
			return;
		}
		bool       acc{ false };
		const bool ran = AnimRecon::SendEvent("FireSingleStart", acc);
		s_ownShot = a_now;
		++s_repeats;
		COVER_DETAIL("FIRE REPEAT: the press {:.3f} s ago got no fire event from the engine, {:.3f} s after the last single shot: FireSingleStart sent {} accepted {} (repeat {})", a_now - tp, a_now - last, ran, acc, s_repeats);
	}

	void Tick(const double a_now, const bool a_posed)
	{
		RepeatTick(a_now, a_posed);
		const auto& cfg = Config::Get();
		if (cfg.poseFireEnd == 0 || s_faulted) {
			return;
		}
		if (!s_checked) {
			CheckAvailable();
		}
		if (!s_available || !s_pending.load()) {
			return;
		}
		if (!a_posed) {
			s_pending.store(false);
			return;
		}
		// the round leaves the weapon in the tick of the press; the plain clip's own mark comes one or two frames later
		if (a_now < s_tPress.load() + static_cast<double>(cfg.poseFireEndDelay) || a_now < s_tRelease.load()) {
			return;
		}
		s_pending.store(false);
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		unsigned long code{ 0 };
		bool          ret{ false };
		if (!Guarded([&] { ret = s_handler(nullptr, player, &s_emptyText); }, code)) {
			s_faulted = true;
			REX::ERROR("FIRE END: exception 0x{:08X} in the game's WeaponFireEnd handler: off for this session", code);
			return;
		}
		++s_calls;
		COVER_DETAIL("FIRE END: the game's WeaponFireEnd handler (ID {}) was called with the player {:.3f} s after the press, {:.3f} s after the release (call {}, returned {})", kWeaponFireEndHandlerId.id(), a_now - s_tPress.load(), a_now - s_tRelease.load(), s_calls, ret);
	}

	Info GetInfo()
	{
		return { s_available, s_faulted, s_calls };
	}
}
