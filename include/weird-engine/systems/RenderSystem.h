#pragma once
#include "weird-engine/components/Transform.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/ResourceManager.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/components/Light3DComponent.h"
#include "weird-renderer/components/MeshRenderer.h"
#include "weird-renderer/resources/DrawCommand.h"
#include "weird-renderer/scene/Light.h"
#include <algorithm>
#include <glm/gtc/constants.hpp>
#include <vector>

namespace WeirdEngine
{
	using namespace ECS;

	namespace RenderSystem
	{
		inline bool isLight2DActive(const Light2DComponent& lc)
		{
			if (lc.color.a <= 1e-4f)
			{
				return false;
			}
			if (lc.type != Light2DType::Directional && lc.radius <= 1e-5f)
			{
				return false;
			}
			return true;
		}

		inline void update(Registry& registry, ResourceManager& resourceManager,
						   std::vector<WeirdRenderer::DrawCommand>& drawQueue,
						   std::vector<WeirdRenderer::Light2D>& lights2D, std::vector<WeirdRenderer::Light3D>& lights3D)
		{
			drawQueue.clear();
			lights2D.clear();
			lights3D.clear();

			registry.forEach<MeshRenderer, Transform>(
				[&](Entity mOwner, MeshRenderer& mr, Transform& t)
				{
					WeirdRenderer::DrawCommand cmd;
					cmd.mesh = &resourceManager.getMesh(mr.mesh);
					cmd.materialIndex = mr.materialIndex;
					cmd.translation = t.position;
					cmd.rotation = t.rotation;
					cmd.scale = t.scale;

					drawQueue.push_back(cmd);
				});

			struct OrderedLight2D
			{
				uint32_t priority;
				uint32_t entityId;
				WeirdRenderer::Light2D light;
			};
			std::vector<OrderedLight2D> orderedLights;

			registry.forEach<Light2DComponent, Transform>(
				[&](Entity mOwner, Light2DComponent& lc, Transform& t)
				{
					if (!isLight2DActive(lc))
					{
						return;
					}

					const float clampedAngleDeg = std::clamp(lc.coneAngle, 0.5f, 180.0f);
					const float clampedPenumbraDeg = std::clamp(lc.conePenumbra, 0.0f, clampedAngleDeg);
					const float clampedTiltDeg = std::clamp(lc.coneTilt, 0.0f, 45.0f);
					const uint32_t typeIdx = static_cast<uint32_t>(lc.type);

					WeirdRenderer::Light2D light;
					light.type = (typeIdx <= 2u) ? typeIdx : 0u;
					light.position = glm::vec2(t.position.x, t.position.y);
					const glm::vec2 fallbackDir =
						(lc.type == Light2DType::Cone) ? glm::vec2(0.0f, -1.0f) : glm::vec2(0.70710678f, 0.70710678f);
					light.direction = WeirdRenderer::normalizeLightDirection2D(lc.direction, fallbackDir);
					light.color = glm::vec4(glm::clamp(glm::vec3(lc.color), glm::vec3(0.0f), glm::vec3(1.0f)),
											std::max(lc.color.a, 0.0f));
					light.radius = std::max(lc.radius, 0.0f);
					light.coneAngle = glm::radians(clampedAngleDeg);
					light.conePenumbra = glm::radians(clampedPenumbraDeg);
					light.coneTilt = glm::radians(clampedTiltDeg);
					light.castShadows = lc.castShadows ? 1u : 0u;

					orderedLights.push_back({lc.type == Light2DType::Directional ? 0u : 1u, mOwner.id, light});
				});

			std::sort(orderedLights.begin(), orderedLights.end(),
					  [](const OrderedLight2D& a, const OrderedLight2D& b)
					  {
						  if (a.priority != b.priority)
						  {
							  return a.priority < b.priority;
						  }
						  return a.entityId < b.entityId;
					  });

			lights2D.reserve(orderedLights.size());
			for (const auto& entry : orderedLights)
			{
				lights2D.push_back(entry.light);
			}

			registry.forEach<Light3DComponent, Transform>(
				[&](Entity mOwner, Light3DComponent& lc, Transform& t)
				{
					WeirdRenderer::Light3D light;
					light.type = static_cast<uint32_t>(lc.type);
					light.color = lc.color;
					light.position = t.position;
					light.rotation = t.rotation;

					lights3D.push_back(light);
				});
		}
	} // namespace RenderSystem
} // namespace WeirdEngine
