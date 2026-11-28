#include "Engine/BlindFire.h"

#include <cmath>
#include <mutex>

#include "Config.h"
#include "Engine/AnimRecon.h"
#include "Engine/CoverPose.h"
#include "Engine/Input.h"
#include "Engine/TallAim.h"
#include "Engine/Frame.h"
#include "Engine/WeaponDraw.h"
#include "Engine/FireEnd.h"
#include "Engine/GraphEvents.h"

namespace Engine::BlindFire
{
	namespace
	{
		std::mutex s_mutex;
		Info       s_info;
		bool       s_low{ true };
		bool       s_startReq{ false };
		bool       s_endReq{ false };
		double     s_tIntoOver{ 0.0 };
		bool       s_aimDown{ false };
		// 1.0.1 (REFERENCE 25, run Y): the first shot after Into can be refused by the graph (the Eon's FireAutoStart 0.58 s after the press). iBlindFireRetry: when no fire event of the
		// engine's own was accepted 0.07 s after that press, a fire press of the plugin's own follows, at most three, 0.09 s apart.
		double     s_firstShotAt{ -1.0 }, s_lastTry{ 0.0 };
		int        s_tries{ 0 };
		bool       s_pendingShot{ false };  // the control was let go during Into: one fire press of our own when Into ends
		int        s_dev{ 0 }, s_id{ 0 };
		double     s_shotEnd{ 0.0 };
		bool       s_dropFire{ false };  // T5.2 tall pose: a fire press that does nothing (no open end in reach, a turn instead): its repeats and its release are swallowed too
		double     s_aimUntil{ 0.0 };

		[[nodiscard]] double Now() { return Frame::Now(); }

		// the pose is on and settled, the weapon is drawn and the aim is not held (caller holds the mutex)
		[[nodiscard]] bool Gate(const double a_now)
		{
			const auto& cfg = Config::Get();
			if (!cfg.poseBlindFire || !CoverPose::Enabled()) {
				return false;
			}
			const auto p = CoverPose::GetInfo();
			return p.state == CoverPose::State::Posed && a_now - p.tPosed >= 0.5 && CoverPose::WeaponState() == 3;
		}

		void ResetLocked(const char* a_why)
		{
			if (s_info.state != State::Idle || s_startReq || s_endReq || s_info.aimDeferred) {
				COVER_DETAIL("BLIND FIRE: reset ({}), state was {}", a_why, ToString(s_info.state));
			}
			s_info.state = State::Idle;
			s_info.aimDeferred = false;
			s_startReq = s_endReq = false;
		}

		bool Send(const char* a_event)
		{
			bool       accepted{ false };
			const bool ran = AnimRecon::SendEvent(a_event, accepted);
			COVER_DETAIL("BLIND FIRE: event {} sent {}, accepted {} (iIsBlindFiring {:g}, iSyncCoverStates {:g}, bIsInCover {:g})", a_event, ran, accepted, CoverPose::VarValue("iIsBlindFiring"), CoverPose::VarValue("iSyncCoverStates"), CoverPose::VarValue("bIsInCover"));
			return ran;
		}
	}

	const char* ToString(const State a_state) noexcept
	{
		switch (a_state) {
		case State::Idle: return "Idle";
		case State::Into: return "Into";
		case State::Firing: return "Firing";
		case State::Linger: return "Linger";
		}
		return "?";
	}

	Info GetInfo()
	{
		std::lock_guard lock(s_mutex);
		return s_info;
	}

	Plan OnFire(const bool a_down, const bool a_pressEdge, const int a_device, const int a_id)
	{
		Plan            plan;
		std::lock_guard lock(s_mutex);
		const double    now = Now();
		const auto&     cfg = Config::Get();
		if (s_dropFire) {
			plan.swallow = true;
			if (!a_down) {
				s_dropFire = false;
			}
			return plan;
		}
		if (!Gate(now) || s_aimDown || s_info.aimDeferred) {
			if (s_info.state != State::Idle && !CoverPose::Active()) {
				ResetLocked("the pose is gone");
			}
			return plan;
		}
		auto& st = s_info.state;
		if (a_down && a_pressEdge && st == State::Idle && CoverPose::GetInfo().lastStance == 5) {
			// T5.2 tall pose: the same end rule as the aim (TallAim.cpp)
			if (!cfg.poseTall || !cfg.poseTallBlindFire) {
				return plan;  // the verb is off at tall cover: the press goes to the game as it did before
			}
			if (TallAim::Busy()) {
				plan.swallow = true;
				s_dropFire = true;
				return plan;
			}
			const auto verb = TallAim::Decide();
			if (verb != Core::TallVerb::Here) {
				COVER_DETAIL("BLIND FIRE: tall cover, the fire press at {:.3f}: {} (the end rule of the aim)", now, Core::ToString(verb));
				if (verb == Core::TallVerb::Turn) {
					TallAim::StartTurn("blind fire", false);
				}
				plan.swallow = true;
				s_dropFire = true;
				return plan;
			}
		}
		if (a_down && a_pressEdge) {
			if (st == State::Idle) {
				s_low = CoverPose::GetInfo().lastStance != 5;
				st = State::Into;
				s_info.tPress = now;
				s_tIntoOver = now + static_cast<double>(s_low ? cfg.blindFireIntoLow : cfg.blindFireIntoTall);
				s_startReq = true;
				s_pendingShot = false;
				s_dev = a_device;
				s_id = a_id;
				++s_info.swallowed;
				COVER_DETAIL("BLIND FIRE: the fire press at {:.3f} is swallowed, {} asked for, Into over at +{:.2f} s", now, s_low ? "BlindFireOverStart" : "BlindFireStart", s_tIntoOver - now);
				plan.swallow = true;
			} else if (st == State::Linger) {
				if (now < s_tIntoOver) {
					st = State::Into;  // the Into clip is still playing: the press waits for it
					s_pendingShot = false;
					++s_info.swallowed;
					plan.swallow = true;
				} else {
					st = State::Firing;
					s_firstShotAt = -1.0;  // a press of the player's own: no retry of the first shot any more
					++s_info.passedInLinger;
					COVER_DETAIL("BLIND FIRE: a press {:.2f} s after the release passes straight to the game (the mode is on)", now - s_info.tRelease);
				}
			} else if (st == State::Into) {
				++s_info.swallowed;
				plan.swallow = true;
			}
			return plan;
		}
		if (a_down) {  // a repeat of the held control
			if (st == State::Into) {
				if (now >= s_tIntoOver) {
					st = State::Firing;
					++s_info.freed;
					s_info.tFreed = now;
					s_firstShotAt = now;
					s_lastTry = now;
					s_tries = 0;
					plan.resetHeld = true;
					COVER_DETAIL("BLIND FIRE: Into is over, {:.3f} s after the press: the held control is passed to the game as a fresh press (device and id of the real control)", now - s_info.tPress);
				} else {
					++s_info.swallowed;
					plan.swallow = true;
				}
			}
			return plan;
		}
		// the release
		if (st == State::Into) {
			st = State::Linger;
			s_info.tRelease = now;
			++s_info.swallowed;
			plan.swallow = true;
			s_pendingShot = true;
			COVER_DETAIL("BLIND FIRE: the control was let go {:.3f} s after the press, before Into was over: one fire press of the plugin's own follows when Into ends", now - s_info.tPress);
		} else if (st == State::Firing) {
			st = State::Linger;
			s_info.tRelease = now;
			COVER_DETAIL("BLIND FIRE: the release passes to the game; the mode stays for {:.2f} s", cfg.blindFireLinger);
		}
		return plan;
	}

	void NoteAimDropped()
	{
		std::lock_guard lock(s_mutex);
		s_aimDown = false;
	}

	Plan OnAim(const bool a_down, const bool a_pressEdge)
	{
		Plan            plan;
		std::lock_guard lock(s_mutex);
		const double    now = Now();
		const auto&     cfg = Config::Get();
		if (s_info.aimDeferred) {
			if (!a_down) {
				s_info.aimDeferred = false;
				s_aimDown = false;
				plan.swallow = true;  // the release of a swallowed press
			} else if (now >= s_aimUntil) {
				s_info.aimDeferred = false;
				s_aimDown = true;
				plan.resetHeld = true;
				COVER_DETAIL("BLIND FIRE: the Out clip is over: the held aim is passed to the game as a fresh press");
			} else {
				plan.swallow = true;
			}
			return plan;
		}
		if (a_down && a_pressEdge && s_info.state != State::Idle) {
			s_endReq = true;
			s_info.state = State::Idle;
			s_info.aimDeferred = true;
			s_aimUntil = now + static_cast<double>(s_low ? cfg.blindFireOutLow : cfg.blindFireOutTall);
			COVER_DETAIL("BLIND FIRE: the aim was pressed during blind fire: BlindFireEnd, the aim press waits {:.2f} s for the Out clip", s_aimUntil - now);
			plan.swallow = true;
			return plan;
		}
		s_aimDown = a_down;
		return plan;
	}

	void Tick(const double a_now)
	{
		std::lock_guard lock(s_mutex);
		const bool      posed = CoverPose::GetInfo().state == CoverPose::State::Posed;
		if (!posed || !Config::Get().poseBlindFire) {
			if (s_info.state != State::Idle || s_info.aimDeferred || s_startReq || s_endReq) {
				ResetLocked(posed ? "bPoseBlindFire is off" : "the pose is not Posed");
			}
			return;
		}
		if (Config::Get().blindFireProbe != 0 && (s_info.state != State::Idle || a_now - s_info.tEndSent < 1.5)) {
			static double s_tProbe{ 0.0 };
			if (a_now - s_tProbe >= 0.04) {
				s_tProbe = a_now;
				float w[3]{}, r[3]{};
				if (WeaponDraw::NodeWorldPos("Weapon", w) && WeaponDraw::NodeWorldPos(nullptr, r)) {
					REX::INFO("BF PROBE t={:+.3f} s after the press, state {}: Weapon ({:.3f},{:.3f},{:.3f}) root ({:.3f},{:.3f},{:.3f}) -> Weapon above the root {:+.3f} m, {:.3f} m from it in the plane", a_now - s_info.tPress, ToString(s_info.state), w[0], w[1], w[2], r[0], r[1], r[2],
						w[2] - r[2], std::sqrt((w[0] - r[0]) * (w[0] - r[0]) + (w[1] - r[1]) * (w[1] - r[1])));
				}
			}
		}
		if (s_startReq) {
			s_startReq = false;
			if (Send(s_low ? "BlindFireOverStart" : "BlindFireStart")) {
				++s_info.starts;
				s_info.tStartSent = a_now;
			}
		}
		if (s_endReq) {
			s_endReq = false;
			if (Send("BlindFireEnd")) {
				++s_info.ends;
				s_info.tEndSent = a_now;
			}
		}
		if (s_pendingShot && s_info.state == State::Linger && a_now >= s_tIntoOver) {
			s_pendingShot = false;
			Input::RequestMadeFire(s_dev, s_id, 0.15f);
			FireEnd::NotePress(a_now);  // 1.0.1: the plugin's own press is a press too; its release comes 0.15 s later
			FireEnd::NoteRelease(a_now + 0.17);
			++s_info.madeShots;
			s_shotEnd = a_now + 0.25;
			s_firstShotAt = a_now;
			s_lastTry = a_now;
			s_tries = 0;
			COVER_DETAIL("BLIND FIRE: Into is over {:.3f} s after the press: the lost tap fires once (a fire press of the plugin's own for 0.15 s)", a_now - s_info.tPress);
		}
		if (s_firstShotAt > 0.0) {
			const auto ef = GraphEvents::GetEngineFire();
			if (Config::Get().blindFireRetry == 0 || !ef.hooked || (s_info.state != State::Firing && s_info.state != State::Linger) || ef.single >= s_firstShotAt - 0.01 || ef.automatic >= s_firstShotAt - 0.01) {
				s_firstShotAt = -1.0;
			} else if (a_now - s_lastTry >= (s_tries == 0 ? 0.07 : 0.09)) {
				if (s_tries >= 3) {
					COVER_DETAIL("BLIND FIRE: iBlindFireRetry: no fire event of the engine's after three presses of the plugin's own: given up");
					s_firstShotAt = -1.0;
				} else {
					++s_tries;
					s_lastTry = a_now;
					Input::RequestMadeFire(s_dev, s_id, 0.08f);
					FireEnd::NotePress(a_now);
					FireEnd::NoteRelease(a_now + 0.10);
					s_shotEnd = (std::max)(s_shotEnd, a_now + 0.25);
					COVER_DETAIL("BLIND FIRE: iBlindFireRetry: the first shot got no fire event from the engine {:.3f} s after its press: a fire press of the plugin's own, try {}", a_now - s_firstShotAt, s_tries);
				}
			}
		}
		if (s_info.state == State::Linger && !s_pendingShot && a_now - s_info.tRelease >= static_cast<double>(Config::Get().blindFireLinger) && a_now >= s_tIntoOver && a_now >= s_shotEnd) {
			s_info.state = State::Idle;
			if (Send("BlindFireEnd")) {
				++s_info.ends;
				s_info.tEndSent = a_now;
			}
		}
	}

	void Reset(const char* a_why)
	{
		std::lock_guard lock(s_mutex);
		ResetLocked(a_why);
	}
}
