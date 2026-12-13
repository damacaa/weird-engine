#pragma once

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		struct BloomSettings
		{
			bool enabled = true;
			float threshold = 1.15f; // Linear radiance threshold (values > 1.0 are HDR highlights/emissives)
			float softKnee = 0.25f;	 // Soft threshold knee [0..1] for smooth glow falloff
			float intensity = 2.5f;	 // Additive bloom blend strength
			float radius = 1.0f;	 // Tent-filter upsample spread multiplier
			int mipCount = 5;		 // Pyramid downsample/upsample levels [1..6]
		};

		struct PostProcessSettings
		{
			BloomSettings bloom{};

			// Tone & color grading
			float exposure = 1.0f;	 // Linear HDR exposure multiplier
			float saturation = 1.0f; // Output color saturation [0..2]
			float contrast = 1.0f;	 // Output color contrast [0.5..2]

			// Optical effects
			bool enableVignette = false;
			float vignetteIntensity = 0.25f; // [0..1]
			float vignetteSmoothness = 0.5f; // [0.05..1]

			bool enableChromaticAberration = false;
			float chromaticAberrationIntensity = 0.003f; // Radial UV offset at screen corners

			// Bilateral surface blur
			bool enableSurfaceBlur = false;
			float surfaceBlurRadius = 3.0f;
			float surfaceBlurSigmaColor = 0.15f;

			// Ordered Bayer dithering
			bool enableDithering = true;
			float ditheringSpread = 0.05f;
			int ditheringColorCount = 16;
		};
	} // namespace WeirdRenderer

	using WeirdRenderer::BloomSettings;
	using WeirdRenderer::PostProcessSettings;
} // namespace WeirdEngine
