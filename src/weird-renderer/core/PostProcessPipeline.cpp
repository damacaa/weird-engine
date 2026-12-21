#include "weird-renderer/core/PostProcessPipeline.h"

#include <algorithm>
#include <cmath>

#ifndef WEIRD_DISABLE_IMGUI
#include <imgui.h>
#endif

#include "weird-engine/Logger.h"
#include "weird-engine/Profiler.h"

#ifndef SHADERS_PATH
#define SHADERS_PATH
#endif // !SHADERS_PATH

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		static inline void invalidatePostColor0()
		{
			if (glInvalidateFramebuffer)
			{
				static constexpr GLenum kColor0 = GL_COLOR_ATTACHMENT0;
				glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &kColor0);
			}
		}

		PostProcessPipeline::MipTarget PostProcessPipeline::createMipTarget(unsigned int width, unsigned int height)
		{
			MipTarget mip;
			mip.width = width;
			mip.height = height;
			mip.texture = Texture(static_cast<int>(width), static_cast<int>(height), Texture::TextureType::LinearData);

			glGenFramebuffers(1, &mip.fbo);
			glBindFramebuffer(GL_FRAMEBUFFER, mip.fbo);
			mip.texture.bind();
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mip.texture.ID, 0);

			if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
			{
				WeirdEngine::Logger::error("PostProcessPipeline framebuffer is not complete!");
			}

			glBindFramebuffer(GL_FRAMEBUFFER, 0);
			return mip;
		}

		void PostProcessPipeline::freeMipChain(std::vector<MipTarget>& chain)
		{
			for (auto& mip : chain)
			{
				if (mip.fbo != 0)
				{
					glDeleteFramebuffers(1, &mip.fbo);
					mip.fbo = 0;
				}
				mip.texture.dispose();
			}
			chain.clear();
		}

		void PostProcessPipeline::bindMipTarget(const MipTarget& target)
		{
			glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
			glViewport(0, 0, static_cast<GLsizei>(target.width), static_cast<GLsizei>(target.height));
			invalidatePostColor0();
		}

		PostProcessPipeline::PostProcessPipeline(const PostProcessSettings& settings, unsigned int renderWidth,
												 unsigned int renderHeight, unsigned int windowWidth,
												 unsigned int windowHeight, RenderPlane& renderPlane,
												 bool transparentBackground)
			: m_settings(settings)
			, m_renderPlane(renderPlane)
			, m_renderWidth(std::max(1u, renderWidth))
			, m_renderHeight(std::max(1u, renderHeight))
			, m_windowWidth(std::max(1u, windowWidth))
			, m_windowHeight(std::max(1u, windowHeight))
			, m_transparentBackground(transparentBackground)
		{
			m_bloomDownsampleShader =
				Shader(SHADERS_PATH "common/screen_plane.vert", SHADERS_PATH "postprocess/bloom_downsample.frag");
			m_bloomUpsampleShader =
				Shader(SHADERS_PATH "common/screen_plane.vert", SHADERS_PATH "postprocess/bloom_upsample.frag");
			m_outputShader =
				Shader(SHADERS_PATH "common/screen_plane.vert", SHADERS_PATH "postprocess/screen_output.frag");

			m_settings.bloom.mipCount = std::clamp(m_settings.bloom.mipCount, 1, MAX_BLOOM_MIPS);
			m_settings.ditheringColorCount = std::max(2, m_settings.ditheringColorCount);

			if (m_settings.bloom.enabled)
			{
				ensureBloomTargets();
			}
		}

		PostProcessPipeline::~PostProcessPipeline()
		{
			free();
			m_bloomDownsampleShader.free();
			m_bloomUpsampleShader.free();
			m_outputShader.free();
		}

		void PostProcessPipeline::resize(unsigned int renderWidth, unsigned int renderHeight, unsigned int windowWidth,
										 unsigned int windowHeight)
		{
			m_renderWidth = std::max(1u, renderWidth);
			m_renderHeight = std::max(1u, renderHeight);
			m_windowWidth = std::max(1u, windowWidth);
			m_windowHeight = std::max(1u, windowHeight);

			const bool wasAllocated = m_bloomTargetsAllocated;
			freeBloomTargets();
			if (wasAllocated || m_settings.bloom.enabled)
			{
				ensureBloomTargets();
			}
		}

		void PostProcessPipeline::free()
		{
			freeBloomTargets();
		}

		void PostProcessPipeline::freeBloomTargets()
		{
			freeMipChain(m_bloomDownMips);
			freeMipChain(m_bloomUpMips);
			m_bloomTargetsAllocated = false;
		}

		void PostProcessPipeline::ensureBloomTargets()
		{
			if (m_bloomTargetsAllocated)
				return;

			unsigned int mipW = std::max(1u, m_renderWidth / 2u);
			unsigned int mipH = std::max(1u, m_renderHeight / 2u);

			m_bloomDownMips.reserve(MAX_BLOOM_MIPS);
			for (int i = 0; i < MAX_BLOOM_MIPS; ++i)
			{
				m_bloomDownMips.push_back(createMipTarget(mipW, mipH));

				if (mipW <= 2u && mipH <= 2u)
					break;

				mipW = std::max(1u, mipW / 2u);
				mipH = std::max(1u, mipH / 2u);
			}

			if (m_bloomDownMips.size() > 1)
			{
				m_bloomUpMips.reserve(m_bloomDownMips.size() - 1);
				for (size_t i = 0; i + 1 < m_bloomDownMips.size(); ++i)
				{
					m_bloomUpMips.push_back(createMipTarget(m_bloomDownMips[i].width, m_bloomDownMips[i].height));
				}
			}

			m_bloomTargetsAllocated = true;
		}

		const Texture* PostProcessPipeline::computeBloom(const Texture& hdrSource, int& outActiveMips)
		{
			PROFILE_SCOPE("Bloom");
			ensureBloomTargets();

			if (m_bloomDownMips.empty())
			{
				outActiveMips = 1;
				return &hdrSource;
			}

			const int activeMips = std::clamp(m_settings.bloom.mipCount, 1, static_cast<int>(m_bloomDownMips.size()));
			outActiveMips = activeMips;

			glDisable(GL_DEPTH_TEST);
			glDisable(GL_BLEND);

			// 1. Progressive downsample chain (Pass 0: prefilter + Karis anti-firefly average)
			m_bloomDownsampleShader.use();
			m_bloomDownsampleShader.setUniform("t_srcTexture", 0);
			m_bloomDownsampleShader.setUniform("u_threshold", m_settings.bloom.threshold);
			m_bloomDownsampleShader.setUniform("u_softKnee", m_settings.bloom.softKnee);
			m_bloomDownsampleShader.setUniform("u_clampMax", 16.0f);

			const Texture* srcTex = &hdrSource;
			unsigned int srcW = static_cast<unsigned int>(std::max(1, hdrSource.getWidth()));
			unsigned int srcH = static_cast<unsigned int>(std::max(1, hdrSource.getHeight()));

			for (int i = 0; i < activeMips; ++i)
			{
				const auto& dst = m_bloomDownMips[i];
				bindMipTarget(dst);

				m_bloomDownsampleShader.setUniform("u_isFirstPass", (i == 0) ? 1 : 0);
				m_bloomDownsampleShader.setUniform(
					"u_srcTexelSize", glm::vec2(1.0f / static_cast<float>(srcW), 1.0f / static_cast<float>(srcH)));
				srcTex->bind(0);

				m_renderPlane.draw(m_bloomDownsampleShader);

				srcTex = &dst.texture;
				srcW = dst.width;
				srcH = dst.height;
			}

			// 2. Progressive tent-filter upsample + accumulate chain (float-blend-free for GLES 3.0 safety)
			if (activeMips == 1)
			{
				Profiler::get().gpuSync();
				return &m_bloomDownMips[0].texture;
			}

			m_bloomUpsampleShader.use();
			m_bloomUpsampleShader.setUniform("t_baseTexture", 0);
			m_bloomUpsampleShader.setUniform("t_blurTexture", 1);

			const Texture* blurTex = &m_bloomDownMips[activeMips - 1].texture;
			unsigned int blurW = m_bloomDownMips[activeMips - 1].width;
			unsigned int blurH = m_bloomDownMips[activeMips - 1].height;
			const float radius = m_settings.bloom.radius;

			for (int i = activeMips - 2; i >= 0; --i)
			{
				const auto& dst = m_bloomUpMips[i];
				bindMipTarget(dst);

				m_bloomUpsampleShader.setUniform(
					"u_filterStep", glm::vec2(radius / static_cast<float>(blurW), radius / static_cast<float>(blurH)));
				m_bloomDownMips[i].texture.bind(0);
				blurTex->bind(1);

				m_renderPlane.draw(m_bloomUpsampleShader);

				blurTex = &dst.texture;
				blurW = dst.width;
				blurH = dst.height;
			}

			Profiler::get().gpuSync();
			return &m_bloomUpMips[0].texture;
		}

		void PostProcessPipeline::syncOutputDefines(bool inputIsHdr)
		{
			const bool needColorGrading = std::abs(m_settings.saturation - 1.0f) > 1e-4f ||
										  std::abs(m_settings.contrast - 1.0f) > 1e-4f ||
										  (!inputIsHdr && std::abs(m_settings.exposure - 1.0f) > 1e-4f);

			const std::pair<const char*, bool> defines[] = {
				{"HDR_INPUT", inputIsHdr},
				{"CHROMATIC_ABERRATION",
				 m_settings.enableChromaticAberration && m_settings.chromaticAberrationIntensity > 1e-5f},
				{"SURFACE_BLUR", m_settings.enableSurfaceBlur},
				{"COLOR_GRADING", needColorGrading},
				{"VIGNETTE", m_settings.enableVignette && m_settings.vignetteIntensity > 1e-4f},
				{"DITHERING", m_settings.enableDithering},
				{"DEBUG_SHOW_BLOOM_MASK", m_debugShowBloomMask},
				{"TRANSPARENT_BACKGROUND", m_transparentBackground},
			};

			uint16_t nextMask = 0;
			for (size_t i = 0; i < std::size(defines); ++i)
			{
				const uint16_t bit = static_cast<uint16_t>(1u << i);
				const bool enabled = defines[i].second;
				if (enabled)
					nextMask |= bit;

				if (((m_activeDefineMask & bit) != 0) != enabled)
				{
					if (enabled)
						m_outputShader.addDefine(defines[i].first);
					else
						m_outputShader.removeDefine(defines[i].first);
				}
			}
			m_activeDefineMask = nextMask;
		}

		void PostProcessPipeline::renderOutput(const Texture& inputTexture, bool inputIsHdr, double time,
											   float renderScale)
		{
			const Texture* bloomTex = nullptr;
			int activeMips = 1;
			if (inputIsHdr)
			{
				bloomTex = computeBloom(inputTexture, activeMips);
			}

			PROFILE_SCOPE("PostProcess Output");

			syncOutputDefines(inputIsHdr);

			glDisable(GL_DEPTH_TEST);
			glDisable(GL_BLEND);
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
			glViewport(0, 0, static_cast<GLsizei>(m_windowWidth), static_cast<GLsizei>(m_windowHeight));

			m_outputShader.use();
			m_outputShader.setUniform("u_time", time);
			m_outputShader.setUniform("u_resolution", glm::vec2(m_windowWidth, m_windowHeight));
			m_outputShader.setUniform("u_renderResolution", glm::vec2(m_renderWidth, m_renderHeight));
			m_outputShader.setUniform("u_renderScale", renderScale);
			m_outputShader.setUniform("u_exposure", m_settings.exposure);
			m_outputShader.setUniform("u_saturation", m_settings.saturation);
			m_outputShader.setUniform("u_contrast", m_settings.contrast);
			m_outputShader.setUniform("u_chromaticAberrationIntensity", m_settings.chromaticAberrationIntensity);
			m_outputShader.setUniform("u_vignetteIntensity", m_settings.vignetteIntensity);
			m_outputShader.setUniform("u_vignetteSmoothness", m_settings.vignetteSmoothness);
			m_outputShader.setUniform("u_surfaceBlurRadius", m_settings.surfaceBlurRadius);
			m_outputShader.setUniform("u_surfaceBlurSigmaColor", m_settings.surfaceBlurSigmaColor);
			m_outputShader.setUniform("u_ditheringSpread", m_settings.ditheringSpread);
			m_outputShader.setUniform("u_ditheringColorCount", m_settings.ditheringColorCount);

			if (bloomTex != nullptr)
			{
				const float normalizedIntensity =
					m_settings.bloom.intensity / static_cast<float>(std::max(1, activeMips));
				m_outputShader.setUniform("t_bloomTexture", 1);
				m_outputShader.setUniform("u_bloomIntensity", normalizedIntensity);
				bloomTex->bind(1);
			}

			m_outputShader.setUniform("t_colorTexture", 0);
			inputTexture.bind(0);

			m_renderPlane.draw(m_outputShader);
			Profiler::get().gpuSync();
		}

		void PostProcessPipeline::renderOutputToTarget(const RenderTarget& target)
		{
			target.bind();
			m_outputShader.use();
			m_renderPlane.draw(m_outputShader);
		}

		void PostProcessPipeline::showDebugUI()
		{
#ifndef WEIRD_DISABLE_IMGUI
			const char* label = "Post-Processing";
			if (!ImGui::CollapsingHeader(label))
				return;

			ImGui::PushID(label);

			ImGui::SeparatorText("Bloom");
			ImGui::Checkbox("Enable Bloom", &m_settings.bloom.enabled);
			ImGui::SliderFloat("Bloom Intensity", &m_settings.bloom.intensity, 0.0f, 5.0f);
			ImGui::SliderFloat("Bloom Threshold", &m_settings.bloom.threshold, 0.0f, 3.0f);
			ImGui::SliderFloat("Bloom Soft Knee", &m_settings.bloom.softKnee, 0.0f, 1.0f);
			ImGui::SliderFloat("Bloom Radius", &m_settings.bloom.radius, 0.25f, 3.0f);
			ImGui::SliderInt("Bloom Mip Levels", &m_settings.bloom.mipCount, 1, MAX_BLOOM_MIPS);
			ImGui::Checkbox("Debug: Show Bloom Mask", &m_debugShowBloomMask);

			ImGui::SeparatorText("Color Grading");
			ImGui::SliderFloat("Exposure", &m_settings.exposure, 0.2f, 3.0f);
			ImGui::SliderFloat("Saturation", &m_settings.saturation, 0.0f, 2.0f);
			ImGui::SliderFloat("Contrast", &m_settings.contrast, 0.5f, 2.0f);

			ImGui::SeparatorText("Optical Effects");
			ImGui::Checkbox("Enable Vignette", &m_settings.enableVignette);
			if (m_settings.enableVignette)
			{
				ImGui::SliderFloat("Vignette Intensity", &m_settings.vignetteIntensity, 0.0f, 1.0f);
				ImGui::SliderFloat("Vignette Smoothness", &m_settings.vignetteSmoothness, 0.05f, 1.0f);
			}

			ImGui::Checkbox("Enable Chromatic Aberration", &m_settings.enableChromaticAberration);
			if (m_settings.enableChromaticAberration)
			{
				ImGui::SliderFloat("Aberration Intensity", &m_settings.chromaticAberrationIntensity, 0.0f, 0.02f,
								   "%.4f");
			}

			ImGui::SeparatorText("Surface Blur");
			ImGui::Checkbox("Enable Surface Blur", &m_settings.enableSurfaceBlur);
			if (m_settings.enableSurfaceBlur)
			{
				ImGui::SliderFloat("Surface Blur Radius", &m_settings.surfaceBlurRadius, 1.0f, 12.0f);
				ImGui::SliderFloat("Surface Blur Edge Threshold", &m_settings.surfaceBlurSigmaColor, 0.01f, 1.0f);
			}

			ImGui::SeparatorText("Dithering");
			ImGui::Checkbox("Enable Dithering", &m_settings.enableDithering);
			if (m_settings.enableDithering)
			{
				ImGui::SliderFloat("Dithering Spread", &m_settings.ditheringSpread, 0.0f, 1.0f);
				ImGui::SliderInt("Dithering Color Count", &m_settings.ditheringColorCount, 2, 32);
			}

			ImGui::PopID();
#endif
		}
	} // namespace WeirdRenderer
} // namespace WeirdEngine
