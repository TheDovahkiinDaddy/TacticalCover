#pragma once

// 1.0.1 (REFERENCE 25): a semi-automatic weapon in the cover pose fires one round per 0.5 to 0.9 s however fast the control is tapped. The plain firesingle clip sends the
// animation mark WeaponFireEnd one or two frames after WeaponFire; the cover FireSingle clips carry no WeaponFireEnd at all, so the attack is over only when the clip is.
// The mark's handler (WeaponFireEndHandler, vtable ID 453347, slot 1 = Address Library ID 104042) clears the firing flags of the actor's equipped weapon. While the pose is
// Posed this module calls that handler for the player after each release of the fire control that went to the game. [Cover] iPoseFireEnd 0 does nothing and checks nothing.

namespace Engine::FireEnd
{
	struct Info
	{
		bool available{ false };
		bool faulted{ false };
		int  calls{ 0 };
	};

	// From the input hook (any thread; atomics only): a fire press or release that was passed to the game.
	void NotePress(double a_now);
	void NoteRelease(double a_now);

	// From the cover tick, every tick. a_posed: the pose is Posed.
	void Tick(double a_now, bool a_posed);

	[[nodiscard]] Info GetInfo();
}
