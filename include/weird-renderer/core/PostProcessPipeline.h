#pragma once

#include <cstdint>
#include <glad/glad.h>
#include <vector>

#include "weird-renderer/core/PostProcessSettings.h"
#include "weird-renderer/core/RenderPlane.h"
#include "weird-renderer/core/RenderTarget.h"
#include "weird-renderer/resources/Shader.h"
#include "weird-renderer/resources/Texture.h"

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		class PostProcessPipeline
		{
		public:
			static constexpr int MAX_BLOOM_MIPS = 6;

			PostProcessPipeline(const PostProcessSettings& settings, unsigned int renderWidth,
								unsigned int renderHeight, unsigned int windowWidth, unsigned int windowHeight,
								RenderPlane& renderPlane, bool transparentBackground = false);
			~PostProcessPipeline();

			void resize(unsigned int renderWidth, unsigned int renderHeight, unsigned int windowWidth,
						unsigned int windowHeight);
			void free();

			bool isBloomActive() const
			{
				return m_settings.bloom.enabled && m_settings.bloom.intensity > 1e-4f;
			}
			void setTransparentBackground(bool enable)
			{
				m_transparentBackground = enable;
			}

			// Final post-processing & blit pass to default framebuffer (0).
			// If inputIsHdr is true, runs bloom on inputTexture and composites + tone-maps in one pass.
			void renderOutput(const Texture& inputTexture, bool inputIsHdr, double time, float renderScale);

			// Re-runs the already-configured final output shader into an offscreen target (e.g. for screenshots).
			void renderOutputToTarget(const RenderTarget& target);

			void showDebugUI();

		private:
			struct MipTarget
			{
				Texture texture;
				GLuint fbo = 0;
				unsigned int width = 0;
				unsigned int height = 0;
			};

			void ensureBloomTargets();
			void freeBloomTargets();
			void syncOutputDefines(bool inputIsHdr);
			const Texture* computeBloom(const Texture& hdrSource, int& outActiveMips);

			static MipTarget createMipTarget(unsigned int width, unsigned int height);
			static void freeMipChain(std::vector<MipTarget>& chain);
			static void bindMipTarget(const MipTarget& target);

			PostProcessSettings m_settings;
			RenderPlane& m_renderPlane;

			unsigned int m_renderWidth = 0;
			unsigned int m_renderHeight = 0;
			unsigned int m_windowWidth = 0;
			unsigned int m_windowHeight = 0;

			Shader m_bloomDownsampleShader;
			Shader m_bloomUpsampleShader;
			Shader m_outputShader;

			std::vector<MipTarget> m_bloomDownMips;
			std::vector<MipTarget> m_bloomUpMips;
			bool m_bloomTargetsAllocated = false;
			bool m_debugShowBloomMask = false;
			bool m_transparentBackground = false;
			uint16_t m_activeDefineMask = 0;
		};
	} // namespace WeirdRenderer
} // namespace WeirdEngine
