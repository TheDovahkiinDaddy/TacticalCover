#pragma once

// 1.0.3 (REFERENCE 25): which weapons have a scope view, learned from the camera without any engine fact beyond the camera state and two graph variables.
// Before 1.0.3 a weapon was marked as soon as the camera left third person for ANY state while the aim control was held, and the mark was permanent; the user's own play
// marked the EquiNOX and an unarmed key from the bleedout camera (state 23), and the Grendel by an unknown way (build\fix103\scope_detection.md). Now:
// - learn: the camera goes from third person (20) to a scope-like state (first person 0; iron sights 3 if bit 2 of the states) while the aim is held, and comes back to third
//   person while the aim is held or within fReturn seconds after it is let go, never through another state in between, and the weapon stayed the same;
// - un-learn: a marked weapon aimed in third person (the aim held, iIsSighted 1, the camera 20) for fUnlearnAim seconds outside the cover pose has no scope view in this game.
// Camera state numbers: RE::CameraStates in CommonLibSF (lib\commonlibsf\include\RE\P\PlayerCamera.h): 0 first person, 3 iron sights, 20 third person, 23 bleedout.

#include <cstdint>

namespace Core
{
	inline constexpr int kCamFirstPerson = 0;
	inline constexpr int kCamIronSights = 3;
	inline constexpr int kCamThirdPerson = 20;

	struct ScopeLearnSettings
	{
		int   states{ 1 };        // bit 1: first person counts as a scope view; bit 2: iron sights too
		float returnTime{ 1.0f };  // the camera must be back in third person this long after the aim was let go
		float unlearnAim{ 1.0f };  // seconds of a third-person aim that take a mark away (0 = never)
		float keyStable{ 0.6f };   // the weapon in the hands has been the same this long
	};

	struct ScopeLearnInput
	{
		double        now{ 0.0 };
		int           cam{ kCamThirdPerson };
		bool          aimHeld{ false };
		bool          sighted{ false };   // iIsSighted > 0.5 on the player's graph
		std::uint32_t key{ 0 };           // the weapon in the hands (0 = none)
		double        keySince{ 0.0 };    // when that key began
		bool          poseBusy{ false };  // the cover pose is on (its graph is not the player's own)
		bool          marked{ false };    // the key is marked scoped now
	};

	struct ScopeLearnStep
	{
		std::uint32_t learn{ 0 };      // mark this key
		std::uint32_t unlearn{ 0 };    // take this key's mark away
		std::uint32_t dropped{ 0 };    // a scope-like view of this key was not learned ...
		const char*   droppedWhy{ "" };  // ... for this reason
		int           droppedCam{ -1 };
	};

	class ScopeLearn
	{
	public:
		[[nodiscard]] ScopeLearnStep Update(const ScopeLearnSettings& a_s, const ScopeLearnInput& a_in);
		void                         Reset();
		[[nodiscard]] bool           Pending() const { return m_pending; }

	private:
		bool          m_prevThird{ true };
		bool          m_pending{ false };
		std::uint32_t m_pendKey{ 0 };
		int           m_pendCam{ -1 };
		double        m_pendAimUp{ -1.0 };
		double        m_sightedSince{ -1.0 };
	};
}
