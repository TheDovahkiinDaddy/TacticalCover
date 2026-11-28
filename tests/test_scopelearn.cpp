// Engine-free tests for Core::ScopeLearn (1.0.3): the sequences of the user's logs (build\fix103\scope_detection.md section 2).

#include "Core/ScopeLearn.h"

#include <cstdio>

namespace
{
	int g_failures = 0;

#define CHECK(cond)                                                     \
	do {                                                                \
		if (!(cond)) {                                                  \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++g_failures;                                               \
		}                                                               \
	} while (false)

	using namespace Core;

	constexpr std::uint32_t kOrion = 0x002773C8;
	constexpr std::uint32_t kGrendel = 0x00028A02;
	constexpr std::uint32_t kEquinox = 0x0001BC4F;

	struct Run
	{
		ScopeLearn         l;
		ScopeLearnSettings s;
		std::uint32_t      learned{ 0 }, unlearned{ 0 }, dropped{ 0 };
		bool               marked{ false };

		void Step(const double a_t, const int a_cam, const bool a_aim, const bool a_sighted, const std::uint32_t a_key, const bool a_pose = false)
		{
			ScopeLearnInput in;
			in.now = a_t;
			in.cam = a_cam;
			in.aimHeld = a_aim;
			in.sighted = a_sighted;
			in.key = a_key;
			in.keySince = 0.0;
			in.poseBusy = a_pose;
			in.marked = marked;
			const auto st = l.Update(s, in);
			if (st.learn) {
				learned = st.learn;
				marked = true;
			}
			if (st.unlearn) {
				unlearned = st.unlearn;
				marked = false;
			}
			if (st.dropped) {
				dropped = st.dropped;
			}
		}
		// a_from to a_to in 20 ms steps with the same readings
		void Span(const double a_from, const double a_to, const int a_cam, const bool a_aim, const bool a_sighted, const std::uint32_t a_key, const bool a_pose = false)
		{
			for (double t = a_from; t < a_to - 1e-9; t += 0.02) {
				Step(t, a_cam, a_aim, a_sighted, a_key, a_pose);
			}
		}
	};

	// m4b9 12:05:11: the Orion's scope: sighted, the camera 20 -> 0 0.08 s later, back to 20 0.4 s after the aim is let go
	void TestRealScope()
	{
		Run r;
		r.Span(1.0, 2.0, kCamThirdPerson, false, false, kOrion);
		r.Span(2.0, 2.08, kCamThirdPerson, true, true, kOrion);
		r.Span(2.08, 3.5, kCamFirstPerson, true, true, kOrion);
		CHECK(r.learned == 0);  // not yet: the view has to come back
		r.Span(3.5, 3.9, kCamFirstPerson, false, false, kOrion);
		r.Span(3.9, 4.5, kCamThirdPerson, false, false, kOrion);
		CHECK(r.learned == kOrion);
		CHECK(r.dropped == 0);
	}

	// real5 02:05:32: in cover with the aim held, the camera 20 -> 23 (bleedout): not learned
	void TestBleedout()
	{
		Run r;
		r.Span(1.0, 2.0, kCamThirdPerson, true, true, kEquinox);
		r.Span(2.0, 6.0, 23, true, false, kEquinox);
		r.Span(6.0, 9.0, 23, false, false, kEquinox);
		r.Span(9.0, 10.0, kCamThirdPerson, false, false, kEquinox);
		CHECK(r.learned == 0);
	}

	// the view toggle to first person while the aim is held: it stays in first person after the release
	void TestViewToggle()
	{
		Run r;
		r.Span(1.0, 2.0, kCamThirdPerson, true, true, kGrendel);
		r.Span(2.0, 2.5, kCamFirstPerson, true, true, kGrendel);
		r.Span(2.5, 5.0, kCamFirstPerson, false, false, kGrendel);
		CHECK(r.learned == 0);
		CHECK(r.dropped == kGrendel);
		// and coming back to third person much later does not learn it either
		r.Span(5.0, 6.0, kCamThirdPerson, false, false, kGrendel);
		CHECK(r.learned == 0);
	}

	// first person, then on to a dialogue (17): dropped
	void TestOtherState()
	{
		Run r;
		r.Span(1.0, 2.0, kCamThirdPerson, true, true, kGrendel);
		r.Span(2.0, 2.3, kCamFirstPerson, true, true, kGrendel);
		r.Span(2.3, 3.0, 17, true, false, kGrendel);
		r.Span(3.0, 4.0, kCamThirdPerson, false, false, kGrendel);
		CHECK(r.learned == 0);
	}

	// a weapon switch during the view: dropped
	void TestKeyChange()
	{
		Run r;
		r.Span(1.0, 2.0, kCamThirdPerson, true, true, kOrion);
		r.Span(2.0, 2.4, kCamFirstPerson, true, true, kOrion);
		r.Span(2.4, 3.0, kCamFirstPerson, true, true, kGrendel);
		r.Span(3.0, 4.0, kCamThirdPerson, false, false, kGrendel);
		CHECK(r.learned == 0);
	}

	// a false mark (the Grendel) aimed in third person for 1 s in the open: the mark goes
	void TestUnlearn()
	{
		Run r;
		r.marked = true;
		r.Span(1.0, 2.0, kCamThirdPerson, false, false, kGrendel);
		r.Span(2.0, 2.9, kCamThirdPerson, true, true, kGrendel);
		CHECK(r.unlearned == 0);
		r.Span(2.9, 3.2, kCamThirdPerson, true, true, kGrendel);
		CHECK(r.unlearned == kGrendel);
		CHECK(!r.marked);
	}

	// ... but not in the pose, not without iIsSighted, and not in pieces shorter than the time
	void TestUnlearnGuards()
	{
		Run r;
		r.marked = true;
		r.Span(1.0, 3.0, kCamThirdPerson, true, true, kGrendel, true);  // in the pose
		CHECK(r.unlearned == 0);
		r.Span(3.0, 5.0, kCamThirdPerson, true, false, kGrendel);  // not sighted
		CHECK(r.unlearned == 0);
		for (double t = 5.0; t < 9.0; t += 1.0) {  // 0.6 s aims with gaps
			r.Span(t, t + 0.6, kCamThirdPerson, true, true, kGrendel);
			r.Span(t + 0.6, t + 1.0, kCamThirdPerson, false, false, kGrendel);
		}
		CHECK(r.unlearned == 0);
		r.s.unlearnAim = 0.0f;  // 0 = never
		r.Span(9.0, 12.0, kCamThirdPerson, true, true, kGrendel);
		CHECK(r.unlearned == 0);
	}

	// a real scope cannot be un-learned: it leaves third person 0.1 s into the aim
	void TestScopeKept()
	{
		Run r;
		r.marked = true;
		for (double t = 1.0; t < 10.0; t += 2.0) {
			r.Span(t, t + 0.1, kCamThirdPerson, true, true, kOrion);
			r.Span(t + 0.1, t + 1.5, kCamFirstPerson, true, true, kOrion);
			r.Span(t + 1.5, t + 2.0, kCamThirdPerson, false, false, kOrion);
		}
		CHECK(r.unlearned == 0);
		CHECK(r.marked);
	}

	// iron sights count only with bit 2
	void TestIronSights()
	{
		Run r;
		r.Span(1.0, 2.0, kCamThirdPerson, true, true, kGrendel);
		r.Span(2.0, 2.5, kCamIronSights, true, true, kGrendel);
		r.Span(2.5, 3.0, kCamThirdPerson, false, false, kGrendel);
		CHECK(r.learned == 0);
		Run r2;
		r2.s.states = 3;
		r2.Span(1.0, 2.0, kCamThirdPerson, true, true, kGrendel);
		r2.Span(2.0, 2.5, kCamIronSights, true, true, kGrendel);
		r2.Span(2.5, 3.0, kCamThirdPerson, false, false, kGrendel);
		CHECK(r2.learned == kGrendel);
	}

	// the weapon just arrived (under 0.6 s): nothing starts
	void TestKeyStable()
	{
		Run r;
		ScopeLearnInput in;
		in.cam = kCamThirdPerson;
		in.aimHeld = true;
		in.key = kOrion;
		in.keySince = 1.0;
		in.now = 1.2;
		(void)r.l.Update(r.s, in);
		in.cam = kCamFirstPerson;
		in.now = 1.3;
		(void)r.l.Update(r.s, in);
		CHECK(!r.l.Pending());
	}
}

int RunScopeLearnTests()
{
	g_failures = 0;
	TestRealScope();
	TestBleedout();
	TestViewToggle();
	TestOtherState();
	TestKeyChange();
	TestUnlearn();
	TestUnlearnGuards();
	TestScopeKept();
	TestIronSights();
	TestKeyStable();
	std::printf("scopelearn tests: %s\n", g_failures == 0 ? "ok" : "FAILED");
	return g_failures;
}
