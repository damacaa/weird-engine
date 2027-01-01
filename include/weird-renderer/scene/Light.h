#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		inline constexpr size_t MAX_LIGHTS_2D = 8;

		inline glm::vec2 normalizeLightDirection2D(const glm::vec2& dir,
												   const glm::vec2& fallback = glm::vec2(0.70710678f, 0.70710678f))
		{
			if (!std::isfinite(dir.x) || !std::isfinite(dir.y))
			{
				return fallback;
			}
			const float lenSq = dir.x * dir.x + dir.y * dir.y;
			if (lenSq <= 1e-8f)
			{
				return fallback;
			}
			return dir / std::sqrt(lenSq);
		}

		struct Light2D
		{
			uint32_t type = 0; // 0 = Directional, 1 = Point, 2 = Cone
			glm::vec2 position = glm::vec2(0.0f);
			glm::vec2 direction = glm::vec2(0.70710678f, 0.70710678f);
			glm::vec4 color = glm::vec4(1.0f); // RGB = sRGB color, A = intensity multiplier
			float radius = 10.0f;
			float coneAngle = 0.785398f;	// Radians (45 deg)
			float conePenumbra = 0.174533f; // Radians (10 deg)
			float coneTilt = 0.174533f;		// Radians (10 deg)
			uint32_t castShadows = 1;
		};

		struct Light3D
		{
			uint32_t type = 0; // 0 = Directional, 1 = Point, 2 = Spot
			glm::vec3 position = glm::vec3(0.0f, 0.0f, 0.0f);
			uint32_t padding = 0;
			glm::vec3 rotation = glm::vec3(0.0f, 0.0f, 0.0f);
			glm::vec4 color = glm::vec4(1.0f);
		};

		using Light = Light3D;
	} // namespace WeirdRenderer
} // namespace WeirdEngine