#pragma once

#include <glm/glm.hpp>

namespace WeirdEngine
{
	struct Lighting2DSettings
	{
		glm::vec3 ambientColor = glm::vec3(1.0f, 1.0f, 1.0f); // sRGB ambient floor (1.0 matches default look)
		float ambientIntensity = 1.0f;						  // Multiplier for ambientColor
		bool enableShadows = true;
		bool enableFullShadows = false;
		bool autoShadowTint = true;							   // Derive tint from background primary color
		glm::vec3 shadowTint = glm::vec3(0.68f, 0.76f, 0.88f); // sRGB manual shadow tint when !autoShadowTint
	};
} // namespace WeirdEngine
