#pragma once

#include "weird-engine/Material3D.h"
#include "weird-engine/vec.h"
#include "weird-renderer/core/Display.h"
#include "weird-renderer/core/RenderPlane.h"
#include "weird-renderer/core/RenderTarget.h"
#include "weird-renderer/resources/DataBuffer.h"
#include "weird-renderer/resources/Shader.h"
#include "weird-renderer/resources/Texture.h"
#include "weird-renderer/scene/Camera.h"
#include "weird-renderer/scene/Light.h"
#include <array>
#include <string>
#include <vector>

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		class SDF3DRenderPipeline
		{
		public:
			struct Config
			{
				unsigned int renderWidth = 800;
				unsigned int renderHeight = 600;
				bool enablePathTracer = true;
				int maxAccumulationFrames = 100;
				float contrast = 1.2f;
				int maxRayMarchSteps = 128;
				int rayBounces = 3;
				float rayMarchEpsilon = 0.001f;
				float maxRayDistance = 1000.0f;
				bool enableAntialiasing = true;
				bool enableHdrOutput = false;
				bool transparentBackground = false;
			};

			SDF3DRenderPipeline(const Config& config, RenderPlane& renderPlane);
			~SDF3DRenderPipeline();

			Shader& getShader();

			struct GBuffer
			{
				Texture& albedo;
				Texture& worldPos;
				Texture& normal;
				Texture& material;
				Texture& depth;
				Texture& backDepth;
			};

			// Renders the SDF 3D scene using ray marching with path-traced accumulation.
			// GBuffer textures come from MeshRenderPipeline and allow the shader to composite
			// mesh surfaces with SDF lighting (SDFs cast light on meshes; meshes don't affect SDFs).
			void render(vec4* shapeData, uint32_t dataSize, uint32_t shapeCount, const std::vector<Light>& lights,
						const Camera& camera, double time, const GBuffer& gbuffer, const Material3D* materials,
						float backgroundAlpha = 1.0f);

			RenderTarget& getRenderTarget();
			Texture& getOutputTexture();

			void resize(unsigned int newWidth, unsigned int newHeight);
			void free();
			void showDebugUI();

			void setAntialiasing(bool enable);
			void setPathTracer(bool enable);
			void setHdrOutput(bool enable);
			void setTransparentBackground(bool enable);

			Config& getConfig()
			{
				return m_config;
			}

		private:
			void updatePipelineDefines();

			Config m_config;
			RenderPlane& m_renderPlane;

			Shader m_sdfShader;
			Shader m_resolveShader;
			DataBuffer* m_shapeDataBuffer;

			Texture m_outputTexture;
			Texture m_depthTexture;
			RenderTarget m_outputRender;

			// Double-buffered accumulation for path tracing
			Texture m_accumTexture[2];
			RenderTarget m_accumRender[2];
			int m_accumIdx;

			glm::mat4 m_oldCameraMatrix;
			int m_frameCounter;
			float m_lastBackgroundAlpha = 1.0f;

			std::array<MaterialPattern, 16> m_lastMaterialPatterns{};
			std::array<std::string, 16> m_lastMaterialCustomCodes{};
			bool m_materialPatternsInitialized = false;
		};
	} // namespace WeirdRenderer
} // namespace WeirdEngine
