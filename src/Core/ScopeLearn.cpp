#include "Core/ScopeLearn.h"

namespace Core
{
	void ScopeLearn::Reset()
	{
		*this = ScopeLearn{};
	}

	ScopeLearnStep ScopeLearn::Update(const ScopeLearnSettings& a_s, const ScopeLearnInput& a_in)
	{
		ScopeLearnStep step;
		const bool     third = a_in.cam == kCamThirdPerson;
		const bool     scopeLike = ((a_s.states & 1) != 0 && a_in.cam == kCamFirstPerson) || ((a_s.states & 2) != 0 && a_in.cam == kCamIronSights);
		const bool     stable = a_in.key != 0 && a_in.now - a_in.keySince >= static_cast<double>(a_s.keyStable);

		// learn: the start of a scope-like view under the aim
		if (!m_pending && m_prevThird && scopeLike && a_in.aimHeld && stable && !a_in.marked) {
			m_pending = true;
			m_pendKey = a_in.key;
			m_pendCam = a_in.cam;
			m_pendAimUp = -1.0;
		}
		if (m_pending) {
			const auto drop = [&](const char* a_why) {
				step.dropped = m_pendKey;
				step.droppedWhy = a_why;
				step.droppedCam = a_in.cam;
				m_pending = false;
			};
			if (!a_in.aimHeld && m_pendAimUp < 0.0) {
				m_pendAimUp = a_in.now;
			}
			if (a_in.key != m_pendKey) {
				drop("the weapon changed");
			} else if (third) {
				// back in third person: with the aim still held, or soon after it was let go (a view toggle stays in first person; a death goes to another state)
				if (m_pendAimUp < 0.0 || a_in.now - m_pendAimUp <= static_cast<double>(a_s.returnTime)) {
					step.learn = m_pendKey;
					m_pending = false;
				} else {
					drop("the camera came back to third person too late after the aim");
				}
			} else if (a_in.cam != m_pendCam) {
				drop("the camera went on to another state");
			} else if (m_pendAimUp >= 0.0 && a_in.now - m_pendAimUp > static_cast<double>(a_s.returnTime)) {
				drop("the camera did not come back to third person after the aim");
			}
		}

		// un-learn: a marked weapon aimed in third person, outside the pose
		const bool aimingThird = a_s.unlearnAim > 0.0f && third && a_in.aimHeld && a_in.sighted && !a_in.poseBusy && stable && a_in.marked;
		if (!aimingThird) {
			m_sightedSince = -1.0;
		} else {
			if (m_sightedSince < 0.0) {
				m_sightedSince = a_in.now;
			}
			if (a_in.now - m_sightedSince >= static_cast<double>(a_s.unlearnAim)) {
				step.unlearn = a_in.key;
				m_sightedSince = -1.0;
			}
		}
		m_prevThird = third;
		return step;
	}
}
