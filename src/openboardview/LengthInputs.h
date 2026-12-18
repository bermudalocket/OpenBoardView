#pragma once

#include "imgui.h"

namespace LengthInputs {
	constexpr float MmPerMil = 0.0254f;

	inline bool InputMm(const char *label, float &mils) {
		float mm = mils * MmPerMil;
		if (!ImGui::InputFloat(label, &mm, 0.f, 0.f, "%.3f")) return false;
		mils = mm / MmPerMil;
		return true;
	}

	inline bool DragMm(const char *label, float &mils, float speed, float min, float max) {
		float mm = mils * MmPerMil;
		if (!ImGui::DragFloat(label, &mm, speed * MmPerMil, min * MmPerMil, max * MmPerMil, "%.3f")) return false;
		mils = mm / MmPerMil;
		return true;
	}
}
