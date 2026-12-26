#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "weird-engine/ecs/Entity.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/services/ServiceProvider.h"
#include "weird-engine/systems/SDFRenderSystem.h"

namespace WeirdEngine::Tools::Shared
{
	struct ShapeInspectorState
	{
		Entity layerEditEntity = INVALID_ENTITY;
		int layerEditValue = 0;
	};

	struct ShapeInspectorCallbacks
	{
		// Invoked before discrete mutations and when continuous drags/sliders activate (for pre-edit undo stacks).
		std::function<void()> onBeforeEdit;
		// Invoked after a property changes with the corresponding ClusterOverrideFlag bitmask.
		std::function<void(uint32_t overrideFlags)> onModified;
		std::function<void(const std::string& filePath)> onEditCustomShape;
		std::function<void(const std::string& filePath)> onReloadCustomShape;
		std::function<void(Entity entity)> onRemoveShape;
		std::function<void(Entity entity, uint16_t newLayer)> onSetLayer;
		std::function<void(Entity entity, int delta)> onMoveOrder;
		std::function<void(Entity entity, bool toEnd)> onMoveToEdge;
		// Optional: sync owner Transform when dragging PosX/PosY on an unbound shape.
		bool syncTransformOnPosDrag = true;
	};

	void renderShapeInspector(Entity e, Registry& registry, ServiceProvider& services,
							  SDFRenderSystemContext& worldRenderContext, ShapeInspectorState& state,
							  const ShapeInspectorCallbacks& cb);
} // namespace WeirdEngine::Tools::Shared
