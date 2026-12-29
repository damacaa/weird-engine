#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "weird-engine/ecs/Entity.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/services/ServiceProvider.h"

namespace WeirdEngine::Tools::Shared
{
	struct ShapeBindingCandidate
	{
		Entity entity = INVALID_ENTITY;
		std::string label;
	};

	enum class ShapeBindingPreset : uint8_t
	{
		None = 0,
		LineAB,
		AttachDot,
		BoneRight,
		BoneUp,
		StretchWidth
	};

	struct ShapeBindingPickRequest
	{
		bool active = false;
		Entity shapeEntity = INVALID_ENTITY;
		int slotIndex = -1;	  // 0..7 for direct slot pick; -1 for preset pick
		int targetSlotAB = 0; // 0 = entityA, 1 = entityB
		ShapeBindingPreset preset = ShapeBindingPreset::None;
		Entity presetEntityA = INVALID_ENTITY; // Stores first picked dot during 2-dot preset picks
		bool keepOffset = true;
		bool pickShape = false; // True when viewport pick targets a Shape entity (ShapeParam source)
	};

	struct ShapeBindingInspectorCallbacks
	{
		std::function<void()> onBeforeEdit;
		std::function<void()> onModified;
		std::function<std::vector<ShapeBindingCandidate>()> getCandidates;
		std::function<std::vector<ShapeBindingCandidate>()> getShapeCandidates;
		std::function<void(const ShapeBindingPickRequest&)> onStartViewportPick;
	};

	void applyShapeBindingPreset(Registry& reg, Entity shapeEntity, ShapeBindingPreset preset, Entity entA, Entity entB,
								 bool keepOffset = true, ShapeService* shapeSvc = nullptr);

	void renderShapeBindingInspector(Entity e, Registry& registry, ServiceProvider& services,
									 const ShapeBindingPickRequest* activePick,
									 const ShapeBindingInspectorCallbacks& cb);
} // namespace WeirdEngine::Tools::Shared
