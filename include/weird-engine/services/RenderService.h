#pragma once

#include <algorithm>
#include <vector>

#include "weird-engine/Background.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/Lighting2D.h"
#include "weird-engine/systems/SDFRenderSystem.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/scene/Light.h"

namespace WeirdEngine
{
	enum class RenderMode
	{
		RayMarching3D,
		RayMarching2D,
		RayMarchingBoth
	};

	class RenderService
	{
	public:
		RenderService(Registry& registry, Entity& cameraEntity, SDFRenderSystemContext& context2D,
					  SDFRenderSystemContext& context3D, SDFRenderSystemContext& contextUI,
					  std::vector<WeirdRenderer::Light2D>& lights2D, std::vector<WeirdRenderer::Light3D>& lights3D,
					  BackgroundParams& background, Lighting2DSettings& lighting2D, RenderMode& renderMode,
					  bool& resetCameraReprojection, float& worldSmoothFactorOverride, bool& worldSmoothFactorDirty)
			: m_registry(registry)
			, m_cameraEntity(cameraEntity)
			, m_context2D(context2D)
			, m_context3D(context3D)
			, m_contextUI(contextUI)
			, m_lights2D(lights2D)
			, m_lights3D(lights3D)
			, m_background(background)
			, m_lighting2D(lighting2D)
			, m_renderMode(renderMode)
			, m_resetCameraReprojection(resetCameraReprojection)
			, m_worldSmoothFactorOverride(worldSmoothFactorOverride)
			, m_worldSmoothFactorDirty(worldSmoothFactorDirty)
		{
		}

		WeirdRenderer::Camera& camera()
		{
			return m_registry.getComponent<ECS::Camera>(m_cameraEntity).camera;
		}

		Entity getCameraEntity() const
		{
			return m_cameraEntity;
		}

		std::vector<WeirdRenderer::Light2D>& getLights2D()
		{
			return m_lights2D;
		}

		std::vector<WeirdRenderer::Light3D>& getLights3D()
		{
			return m_lights3D;
		}

		BackgroundParams& getBackground()
		{
			return m_background;
		}

		const BackgroundParams& getBackground() const
		{
			return m_background;
		}

		Lighting2DSettings& getLighting2D()
		{
			return m_lighting2D;
		}

		const Lighting2DSettings& getLighting2D() const
		{
			return m_lighting2D;
		}

		RenderMode getRenderMode() const
		{
			return m_renderMode;
		}

		SDFRenderSystemContext& getContext2D()
		{
			return m_context2D;
		}

		SDFRenderSystemContext& getContext3D()
		{
			return m_context3D;
		}

		SDFRenderSystemContext& getContextUI()
		{
			return m_contextUI;
		}

		void forceShaderRefresh2D()
		{
			m_context2D.shapesNeedUpdate = true;
		}

		void forceShaderRefresh3D()
		{
			m_context3D.shapesNeedUpdate = true;
		}

		void forceShaderRefreshUI()
		{
			m_contextUI.shapesNeedUpdate = true;
		}

		void forceShaderRefresh()
		{
			forceShaderRefresh2D();
			forceShaderRefresh3D();
			forceShaderRefreshUI();
		}

		void resetCameraReprojection()
		{
			m_resetCameraReprojection = true;
		}

		void setWorldSmoothFactor(float smoothFactor)
		{
			m_worldSmoothFactorOverride = std::max(0.0f, smoothFactor);
			m_worldSmoothFactorDirty = true;
		}

		void resetWorldSmoothFactor()
		{
			m_worldSmoothFactorOverride = -1.0f;
			m_worldSmoothFactorDirty = true;
		}

		float getWorldSmoothFactorOverride() const
		{
			return m_worldSmoothFactorOverride;
		}

	private:
		Registry& m_registry;
		Entity& m_cameraEntity;
		SDFRenderSystemContext& m_context2D;
		SDFRenderSystemContext& m_context3D;
		SDFRenderSystemContext& m_contextUI;
		std::vector<WeirdRenderer::Light2D>& m_lights2D;
		std::vector<WeirdRenderer::Light3D>& m_lights3D;
		BackgroundParams& m_background;
		Lighting2DSettings& m_lighting2D;
		RenderMode& m_renderMode;
		bool& m_resetCameraReprojection;
		float& m_worldSmoothFactorOverride;
		bool& m_worldSmoothFactorDirty;
	};
} // namespace WeirdEngine
