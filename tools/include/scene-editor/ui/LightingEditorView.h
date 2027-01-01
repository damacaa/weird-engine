#pragma once

#include "scene-editor/core/EditorContext.h"
#include "weird-renderer/components/Light2DComponent.h"
#include <vector>

namespace WeirdEngine::Tools::SceneEd
{
	class SceneOperations;

	struct Light2DSlotInfo
	{
		Entity entity = INVALID_ENTITY;
		int slotIndex = -1; // 0..MAX_LIGHTS_2D-1 rendered, >= MAX_LIGHTS_2D overflowed, -1 inactive/no Transform
		bool active = false;
		bool hasTransform = false;
	};

	class LightingEditorView
	{
	public:
		static const char* getLightTypeLabel(Light2DType type);
		static const char* getLightTypeBadge(Light2DType type);
		static std::vector<Light2DSlotInfo> collectLight2DSlots(Registry& registry);
		static bool findLight2DSlot(Registry& registry, Entity entity, Light2DSlotInfo& outInfo,
									size_t& outActiveCount);
		static void renderLight2DCreationMenuItems(const vec2& spawnPos, SceneOperations& sceneOps);

		void renderLightingTab(EditorContext& ctx, SceneOperations& sceneOps);
	};
} // namespace WeirdEngine::Tools::SceneEd
