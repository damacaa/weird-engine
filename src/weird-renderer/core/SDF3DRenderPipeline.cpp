
#include "weird-renderer/core/SDF3DRenderPipeline.h"

#include <algorithm>
#ifndef WEIRD_DISABLE_IMGUI
#include <imgui.h>
#endif
#include "weird-audio/AudioEngine.h"
#include "weird-engine/Profiler.h"

#ifndef SHADERS_PATH
#define SHADERS_PATH
#endif // !SHADERS_PATH

namespace WeirdEngine
{
	namespace WeirdRenderer
	{

		SDF3DRenderPipeline::SDF3DRenderPipeline(const Config& config, RenderPlane& renderPlane)
			: m_config(config)
			, m_renderPlane(renderPlane)
			, m_shapeDataBuffer(nullptr)
			, m_accumIdx(0)
			, m_frameCounter(0)
			, m_oldCameraMatrix(glm::mat4(0.0f))
		{
			m_sdfShader = Shader(SHADERS_PATH "common/screen_plane.vert", SHADERS_PATH "3d/sdf_raymarching.frag");
			m_resolveShader =
				Shader(SHADERS_PATH "common/screen_plane.vert", SHADERS_PATH "postprocess/linear_to_srgb.frag");
			m_shapeDataBuffer = new DataBuffer();
			resize(config.renderWidth, config.renderHeight);

			updatePipelineDefines();

			m_sdfShader.addDefine("MESH_SHADOW_SDF");
		}

		SDF3DRenderPipeline::~SDF3DRenderPipeline()
		{
			free();
			delete m_shapeDataBuffer;
		}

		void SDF3DRenderPipeline::updatePipelineDefines()
		{
			if (m_config.enablePathTracer)
			{
				m_sdfShader.addDefine("PATH_TRACING");
				m_resolveShader.removeDefine("FXAA");
				if (m_config.enableAntialiasing)
				{
					m_sdfShader.addDefine("ANTIALIASING");
				}
				else
				{
					m_sdfShader.removeDefine("ANTIALIASING");
				}
			}
			else
			{
				m_sdfShader.removeDefine("PATH_TRACING");
				m_sdfShader.removeDefine("ANTIALIASING");
				if (m_config.enableAntialiasing)
				{
					m_resolveShader.addDefine("FXAA");
				}
				else
				{
					m_resolveShader.removeDefine("FXAA");
				}
			}

			if (m_config.enableHdrOutput)
			{
				m_resolveShader.addDefine("HDR_OUTPUT");
			}
			else
			{
				m_resolveShader.removeDefine("HDR_OUTPUT");
			}

			if (m_config.transparentBackground)
			{
				m_sdfShader.addDefine("TRANSPARENT_BACKGROUND");
			}
			else
			{
				m_sdfShader.removeDefine("TRANSPARENT_BACKGROUND");
			}
		}

		void SDF3DRenderPipeline::setHdrOutput(bool enable)
		{
			if (m_config.enableHdrOutput != enable)
			{
				m_config.enableHdrOutput = enable;
				updatePipelineDefines();
			}
		}

		void SDF3DRenderPipeline::setTransparentBackground(bool enable)
		{
			if (m_config.transparentBackground != enable)
			{
				m_config.transparentBackground = enable;
				m_frameCounter = 0;
				updatePipelineDefines();
			}
		}

		void SDF3DRenderPipeline::setAntialiasing(bool enable)
		{
			if (m_config.enableAntialiasing != enable)
			{
				m_config.enableAntialiasing = enable;
				m_frameCounter = 0;
				updatePipelineDefines();
			}
		}

		void SDF3DRenderPipeline::setPathTracer(bool enable)
		{
			if (m_config.enablePathTracer != enable)
			{
				m_config.enablePathTracer = enable;
				m_frameCounter = 0;
				updatePipelineDefines();
			}
		}

		Shader& SDF3DRenderPipeline::getShader()
		{
			return m_sdfShader;
		}

		void SDF3DRenderPipeline::render(vec4* shapeData, uint32_t dataSize, uint32_t shapeCount,
										 const std::vector<Light>& lights, const Camera& camera, double time,
										 const GBuffer& gbuffer, const Material3D* materials, float backgroundAlpha)
		{
			// Reset frame counter when path tracer is disabled (no accumulation in realtime)
			if (!m_config.enablePathTracer)
				m_frameCounter = 0;

			// Inject custom 3D material patterns if any changed
			bool customPatternsDirty = false;
			bool hasAnyCustomPattern = false;
			for (int i = 0; i < 16; ++i)
			{
				const bool wasCustom = m_materialPatternsInitialized &&
									   (m_lastMaterialPatterns[i] == MaterialPattern::Custom) &&
									   !m_lastMaterialCustomCodes[i].empty();
				const bool isCustom =
					(materials[i].pattern == MaterialPattern::Custom) && !materials[i].customPatternCode.empty();
				if (isCustom)
				{
					hasAnyCustomPattern = true;
				}
				if (wasCustom != isCustom ||
					(isCustom && m_lastMaterialCustomCodes[i] != materials[i].customPatternCode))
				{
					customPatternsDirty = true;
				}
			}

			if (!m_materialPatternsInitialized || customPatternsDirty)
			{
				m_materialPatternsInitialized = true;
				for (int i = 0; i < 16; ++i)
				{
					m_lastMaterialPatterns[i] = materials[i].pattern;
					m_lastMaterialCustomCodes[i] = materials[i].customPatternCode;
				}

				if (customPatternsDirty)
				{
					std::string injectedCode;
					if (hasAnyCustomPattern)
					{
						injectedCode = "#define HAS_CUSTOM_PATTERNS\n";
						std::string dispatch =
							"vec3 evaluateCustomPattern(int id, MaterialData mat, vec3 worldPos, vec3 normal)\n{\n";
						for (int i = 0; i < 16; ++i)
						{
							if (materials[i].pattern == MaterialPattern::Custom &&
								!materials[i].customPatternCode.empty())
							{
								std::string fnName = "evaluateCustomPattern_" + std::to_string(i);
								injectedCode += "vec3 " + fnName +
												"(MaterialData mat, vec3 worldPos, vec3 normal)\n{\n" +
												materials[i].customPatternCode + "\n}\n";
								dispatch += "\tif (id == " + std::to_string(i) + ") return " + fnName +
											"(mat, worldPos, normal);\n";
							}
						}
						dispatch += "\treturn mat.color.xyz;\n}\n";
						injectedCode += dispatch;
					}
					m_sdfShader.setFragmentIncludeCode(2, injectedCode, true);
					m_frameCounter = 0;
				}
			}

			// Trigger shader hot-reload/recompilation checks before deciding whether to raymarch
			bool shaderChanged = m_sdfShader.hasRecompiled();
			m_sdfShader.use();
			shaderChanged = shaderChanged || m_sdfShader.hasRecompiled();

			const float clampedBgAlpha =
				m_config.transparentBackground ? std::clamp(backgroundAlpha, 0.0f, 1.0f) : 1.0f;
			const bool bgAlphaChanged = std::abs(clampedBgAlpha - m_lastBackgroundAlpha) > 1e-4f;

			// Detect camera movement and restart accumulation
			bool cameraMoved = (m_oldCameraMatrix != camera.view);
			if (cameraMoved || shaderChanged || bgAlphaChanged)
			{
				m_frameCounter = 0;
				m_oldCameraMatrix = camera.view;
				m_lastBackgroundAlpha = clampedBgAlpha;
			}

			bool shouldRaymarch = !m_config.enablePathTracer || (m_frameCounter < m_config.maxAccumulationFrames);
			if (shouldRaymarch)
			{
				int previousAccumIdx = m_accumIdx;
				m_accumIdx = (m_accumIdx + 1) % 2;

				m_accumRender[m_accumIdx].bind();

				float shaderFov = 1.0f / tan(camera.fov * 0.5f * 0.01745329f); // PI / 180
				m_sdfShader.setUniform("u_camMatrix", camera.view);
				m_sdfShader.setUniform("u_viewProjection", camera.cameraMatrix);
				m_sdfShader.setUniform("u_fov", shaderFov);
				m_sdfShader.setUniform("u_time", (float)time);
				m_sdfShader.setUniform("u_audioVolume", WeirdAudio::AudioEngine::getInstance().getAudioVolume());
				m_sdfShader.setUniform("u_resolution", glm::vec2(m_config.renderWidth, m_config.renderHeight));
				for (int i = 0; i < 16; i++)
				{
					std::string prefix = "u_materials[" + std::to_string(i) + "].";
					m_sdfShader.setUniform(prefix + "color", materials[i].color);
					m_sdfShader.setUniform(prefix + "metallic", materials[i].metallic);
					m_sdfShader.setUniform(prefix + "roughness", materials[i].roughness);
					m_sdfShader.setUniform(prefix + "pattern", (int)materials[i].pattern);
					m_sdfShader.setUniform(prefix + "patternScale", materials[i].patternScale);
					m_sdfShader.setUniform(prefix + "secondaryColor", materials[i].secondaryColor);
					m_sdfShader.setUniform(prefix + "emission", materials[i].emission);
				}
				m_sdfShader.setUniform("u_near", camera.nearPlane);
				m_sdfShader.setUniform("u_far", camera.farPlane);
				m_sdfShader.setUniform("u_frameCounter", m_frameCounter);
				m_sdfShader.setUniform("u_rayBounces", m_config.rayBounces);
				if (m_config.transparentBackground)
				{
					m_sdfShader.setUniform("u_backgroundAlpha", clampedBgAlpha);
				}

				int numLights = std::min((int)lights.size(), 8);
				m_sdfShader.setUniform("u_numLights", numLights);
				for (int i = 0; i < numLights; i++)
				{
					std::string prefix = "u_lights[" + std::to_string(i) + "].";
					m_sdfShader.setUniform(prefix + "position", lights[i].position);
					m_sdfShader.setUniform(prefix + "direction", lights[i].rotation);
					m_sdfShader.setUniform(prefix + "color", lights[i].color);
					m_sdfShader.setUniform(prefix + "type", (int)lights[i].type);
				}

				// Previous accumulation frame and GBuffer textures
				m_sdfShader.setUniform("t_previousColor", 0);
				m_accumTexture[previousAccumIdx].bind(0);

				m_sdfShader.setUniform("t_depthTexture", 1);
				gbuffer.depth.bind(1);

				// Shape data buffer
				m_sdfShader.setUniform("t_shapeBuffer", 2);
				m_shapeDataBuffer->uploadData<vec4>(shapeData, dataSize);
				m_shapeDataBuffer->bind(2);

				// GBuffer colour attachments
				m_sdfShader.setUniform("t_gbufferAlbedo", 3);
				gbuffer.albedo.bind(3);
				m_sdfShader.setUniform("t_gbufferWorldPos", 4);
				gbuffer.worldPos.bind(4);
				m_sdfShader.setUniform("t_gbufferNormal", 5);
				gbuffer.normal.bind(5);
				m_sdfShader.setUniform("t_gbufferMaterial", 6);
				gbuffer.material.bind(6);

				m_sdfShader.setUniform("t_gbufferBackDepth", 7);
				gbuffer.backDepth.bind(7);

				m_sdfShader.setUniform("u_loadedObjects", (int)dataSize);
				m_sdfShader.setUniform("u_shapeCount", (int)shapeCount);

				m_renderPlane.draw(m_sdfShader);
				m_frameCounter++;
			}

			// Resolve accumulation result to the main output target (applying contrast & gamma)
			m_outputRender.bind();

			m_resolveShader.use();
			m_resolveShader.setUniform("t_input", 0);
			m_resolveShader.setUniform("u_contrast", m_config.contrast);
			m_resolveShader.setUniform("u_inverseResolution",
									   glm::vec2(1.0f / m_config.renderWidth, 1.0f / m_config.renderHeight));
			m_accumTexture[m_accumIdx].bind(0);

			glDisable(GL_DEPTH_TEST);
			m_renderPlane.draw(m_resolveShader);
			glEnable(GL_DEPTH_TEST);

			// Keep output bound so geometry can be rendered on top
			m_outputRender.bind();
			Profiler::get().gpuSync();
		}

		RenderTarget& SDF3DRenderPipeline::getRenderTarget()
		{
			return m_outputRender;
		}

		Texture& SDF3DRenderPipeline::getOutputTexture()
		{
			return m_outputTexture;
		}

		void SDF3DRenderPipeline::resize(unsigned int newWidth, unsigned int newHeight)
		{
			free();

			m_config.renderWidth = newWidth;
			m_config.renderHeight = newHeight;

			m_outputTexture = Texture(newWidth, newHeight, Texture::TextureType::Data);
			m_depthTexture = Texture(newWidth, newHeight, Texture::TextureType::Depth);
			m_outputRender = RenderTarget(false);
			m_outputRender.bindColorTextureToFrameBuffer(m_outputTexture);
			m_outputRender.bindDepthTextureToFrameBuffer(m_depthTexture);

			m_accumTexture[0] = Texture(newWidth, newHeight, Texture::TextureType::AccumulationData);
			m_accumTexture[1] = Texture(newWidth, newHeight, Texture::TextureType::AccumulationData);
			m_accumRender[0] = RenderTarget(false);
			m_accumRender[0].bindColorTextureToFrameBuffer(m_accumTexture[0]);
			m_accumRender[0].bindDepthTextureToFrameBuffer(m_depthTexture);
			m_accumRender[1] = RenderTarget(false);
			m_accumRender[1].bindColorTextureToFrameBuffer(m_accumTexture[1]);
			m_accumRender[1].bindDepthTextureToFrameBuffer(m_depthTexture);

			m_accumIdx = 0;
			m_frameCounter = 0;
		}

		void SDF3DRenderPipeline::free()
		{
			m_outputRender.free();
			m_accumRender[0].free();
			m_accumRender[1].free();

			m_outputTexture.dispose();
			m_depthTexture.dispose();
			m_accumTexture[0].dispose();
			m_accumTexture[1].dispose();
		}

		void SDF3DRenderPipeline::showDebugUI()
		{
#ifndef WEIRD_DISABLE_IMGUI
			const char* label = "3D SDF Settings";
			if (!ImGui::CollapsingHeader(label))
				return;

			ImGui::PushID(label);

			if (ImGui::Checkbox("Enable Path Tracer", &m_config.enablePathTracer))
			{
				WeirdEngine::Logger::log(std::string("Path tracer ") +
										 (m_config.enablePathTracer ? "enabled" : "disabled"));
				m_frameCounter = 0;
				updatePipelineDefines();
			}

			if (ImGui::Checkbox("Enable Anti-Aliasing", &m_config.enableAntialiasing))
			{
				WeirdEngine::Logger::log(std::string("Anti-Aliasing ") +
										 (m_config.enableAntialiasing ? "enabled" : "disabled"));
				m_frameCounter = 0;
				updatePipelineDefines();
			}

			ImGui::SliderFloat("Contrast", &m_config.contrast, 1.0f, 10.0f);

			if (m_config.enablePathTracer)
			{
				if (ImGui::SliderInt("Bounces", &m_config.rayBounces, 1, 10))
					m_frameCounter = 0;

				if (ImGui::SliderInt("Max Accumulation Frames", &m_config.maxAccumulationFrames, 10, 1000))
					m_frameCounter = 0;

				int progress = std::min(m_frameCounter, m_config.maxAccumulationFrames);
				ImGui::LabelText("Accumulation Progress", "%d / %d frames", progress, m_config.maxAccumulationFrames);
			}

			ImGui::PopID();
#endif
		}

	} // namespace WeirdRenderer
} // namespace WeirdEngine
