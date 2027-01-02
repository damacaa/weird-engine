#pragma once
#include <string>

#include "weird-engine/vec.h"
#include "weird-renderer/core/PostProcessSettings.h"

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		class Display
		{
		public:
			inline static int width;
			inline static int height;

			inline static int rWidth;
			inline static int rHeight;

		private:
			Display();
		};

		enum class MotionBlurMethod
		{
			AsymmetricDelta,
			FillOverride,
			Delta = AsymmetricDelta
		};

		struct DisplaySettings
		{
			int width = 800, height = 800, x = 50, y = 50;
			bool fullscreen = false, vSyncEnabled = true;
			bool enableWindowDecorations = true;
			bool transparentBackground = false;
			bool alwaysOnTop = false;
			bool disableRenderingWhenUnfocused = false;
			float distanceSampleScale = 0.5f, internalResolutionScale = 1.0f, refreshRate = 60.0f;
			float worldDistanceOverscan = 0.1f;
			bool enableMaterialBlending = true;
			bool enableMotionBlur = true;
			float motionBlurBlendSpeed = 25.0f;
			MotionBlurMethod motionBlurMethod = MotionBlurMethod::AsymmetricDelta;
			PostProcessSettings postProcess{};
			vec3 shadowTint = vec3(0.4f, 0.6f, 0.8f);
			float worldSmoothFactor = 0.5f;
			float uiSmoothFactor = 3.0f;
			float worldAmbientOcclusionStrength = 0.2f;
			float uiAmbientOcclusionStrength = 0.3f;
			bool enable2DLigthing = true;
			bool enableTransparentShadows = true;
			float sssStrength = 1.0f;
			float sssRadius = 0.005f;
			float edgeNormalWidth = 0.024f;
			float glassDispersion = 0.35f;
			float raymarching3DContrast = 1.2f;
			bool enable3DPathTracer = true;

			std::string windowTitle = "Weird Engine";
		};
	} // namespace WeirdRenderer

	using WeirdRenderer::MotionBlurMethod;
} // namespace WeirdEngine
