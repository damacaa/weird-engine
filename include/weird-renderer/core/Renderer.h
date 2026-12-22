#pragma once

#include <string>
#include <vector>

#include "weird-audio/AudioEngine.h"
#include "weird-renderer/core/Display.h"
#include "weird-renderer/core/MeshRenderPipeline.h"
#include "weird-renderer/core/PostProcessPipeline.h"
#include "weird-renderer/core/RenderTarget.h"
#include "weird-renderer/core/SDF2DRenderPipeline.h"
#include "weird-renderer/core/SDF3DRenderPipeline.h"
#include "weird-renderer/core/SDLInitializer.h"
#include "weird-renderer/resources/DataBuffer.h"

#include "weird-engine/Scene.h"
#include "weird-renderer/core/RenderPlane.h"

#include <stb/stb_image.h>
#include <stb/stb_image_write.h>

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		class Renderer
		{

		public:
			Renderer(const DisplaySettings& settings, SDL_Window*& window);
			~Renderer();
			void render(Scene& scene, const double time, const double delta);
			void setWindowTitle(const char* name);
			void setWindowSize(unsigned int width, unsigned int height);
			void handleEvent(const SDL_Event& event);

			SDL_Window* getWindow();
			void resetCameraReprojection();
			bool isRenderingDisabledWhenUnfocused() const
			{
				return m_disableRenderingWhenUnfocused;
			}
			void setDisableRenderingWhenUnfocused(bool disable)
			{
				m_disableRenderingWhenUnfocused = disable;
			}
			bool areWindowDecorationsEnabled() const
			{
				return m_enableWindowDecorations;
			}
			void setWindowDecorations(bool enabled);
			bool isTransparentBackgroundEnabled() const
			{
				return m_transparentBackground;
			}
			void setTransparentBackground(bool enabled);
			bool isAlwaysOnTop() const
			{
				return m_window && (SDL_GetWindowFlags(m_window) & SDL_WINDOW_ALWAYS_ON_TOP) != 0;
			}
			void setAlwaysOnTop(bool enabled)
			{
				if (m_window)
					SDL_SetWindowAlwaysOnTop(m_window, enabled);
			}

		private:
			Texture& renderScene(Scene& scene, const double time, const double delta);

			SDL_Window* m_window;
			unsigned int m_windowWidth, m_windowHeight;
			float m_distanceSampleScale;
			float m_renderScale;
			unsigned int m_renderWidth, m_renderHeight;

			bool m_vSyncEnabled;
			bool m_enableWindowDecorations = true;
			bool m_transparentBackground = false;
			bool m_disableRenderingWhenUnfocused = false;
			float m_targetRefreshRate;
			float m_defaultWorldSmoothFactor;

			// Render pipelines
			SDF2DRenderPipeline* m_worldPipeline;
			SDF2DRenderPipeline* m_uiPipeline;
			SDF3DRenderPipeline* m_3DWorldPipeline;
			MeshRenderPipeline* m_meshPipeline;
			PostProcessPipeline* m_postProcessPipeline;

			RenderTarget m_combinationRender;
			RenderTarget m_outputResolutionRender;

			RenderPlane m_renderPlane;

			Texture m_combineResultTexture;
			Texture m_outputTexture;

			Camera m_uiCamera;

			bool m_takeScreenshot = false;
			std::string m_lastScreenshotPath;

			// Stats UI (F4)
			bool m_showDebugUI = false;
			bool m_showStatsUI = false;
			static constexpr int STATS_HISTORY_SIZE = 128;
			float m_frametimeHistory[STATS_HISTORY_SIZE] = {};
			int m_historyOffset = 0;
			uint64_t m_lastSceneInstanceId = 0;

			void output(Scene& scene, Texture& texture, bool worldIsHdr, const double delta);
			void freeAll();
			void drawStatsUI(Scene& scene, double delta);
			void updateVSyncSetting();
		};

	} // namespace WeirdRenderer
} // namespace WeirdEngine
