#pragma once
#include "weird-engine/ColorPalette.h"
#include "weird-engine/vec.h"
#include <cstdint>
#include <string>

namespace WeirdEngine
{
	enum class Pattern2D : uint32_t
	{
		None = 0,
		Checkers = 1,
		PerlinNoise = 2,
		Waves = 3,
		Gradient = 4,
		TopEdge = 5,
		Custom = 6
	};

	struct Material2D
	{
		uint16_t id = 0;
		std::string name = "";

		vec4 color = vec4(1.0f); // Primary fill color

		// Currently unsupported. Would require rewritting the material blending shader
		vec4 secondaryColor = vec4(0.0f, 0.0f, 0.0f, 1.0f); // Secondary color for patterns/gradients
		Pattern2D pattern = Pattern2D::None;
		float patternScale = 1.0f;
		float emission = 0.0f;	 // Self-illumination radiance multiplier (>= 0)
		float subsurface = 1.0f; // Subsurface scattering strength/depth for opaque liquid shading [0..2]
		float roughness = 0.12f; // Surface roughness [0..1] (frosted glass blur & glass specular width)

		// Custom GLSL function body evaluated when pattern == Pattern2D::Custom.
		// Available: mat (color, secondaryColor, patternScale, emission, subsurface, roughness), worldPos (vec2),
		// dist (float, signed distance in world units, < 0 inside shapes),
		// normal (vec2, outward unit SDF normal), u_time, u_resolution, hash(vec2).
		// Must return a vec4 RGBA color (sRGB).
		std::string customPatternCode = "";

		void setCustomPattern(std::string glslCode)
		{
			pattern = Pattern2D::Custom;
			customPatternCode = std::move(glslCode);
		}
	};

	struct Material2DHandle
	{
		uint16_t id = 0;
		constexpr Material2DHandle(uint16_t id = 0)
			: id(id)
		{
		}
		constexpr Material2DHandle(const Material2D& mat)
			: id(mat.id)
		{
		}
		constexpr operator uint16_t() const
		{
			return id;
		}
	};
} // namespace WeirdEngine
