#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <imgui.h>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

#include "weird-engine/components/Transform.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/math/Default3DSDFs.h"
#include "weird-engine/services/ClusterService.h"
#include "weird-engine/services/Material2DService.h"
#include "weird-engine/services/SerializationService.h"
#include "weird-engine/services/ShapeService.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-engine/vec.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/components/Shape.h"

namespace WeirdEngine::Tools::Shared
{
	const char* getDefaultShapeParamLabel(ShapeId shapeId, int paramIdx);

	std::string getShapeParamLabel(const Shape& s, const ShapeService& shapes, int paramIdx);

	std::string getShapeDisplayName(const Shape& s, const ShapeService& shapes);

	std::string getMaterialName(uint16_t id, const Material2DService& materials);

	bool renderMaterialSelector(const char* label, uint16_t& currentMat, const Material2DService& materials);

	bool renderMaterialSelector(const char* label, unsigned int& currentMat, const Material2DService& materials);

	void initDefaultShapeParameters(Shape& s, ShapeId shapeType, vec2 pos);

	std::vector<Entity> getShapesInLayer(Registry& reg, uint16_t layer, Entity ignoreCamera,
										 const SerializationService* ser = nullptr);

	std::vector<uint16_t> getUsedShapeLayers(Registry& reg, Entity ignoreCamera,
											 const SerializationService* ser = nullptr);

	void normalizeLayerOrders(Registry& reg, uint16_t layer, Entity ignoreCamera,
							  const SerializationService* ser = nullptr,
							  const std::function<void(Entity, uint32_t)>& onOverride = nullptr);

	bool setShapeLayer(Registry& reg, Entity e, uint16_t newLayer, Entity ignoreCamera,
					   const SerializationService* ser = nullptr,
					   const std::function<void(Entity, uint32_t)>& onOverride = nullptr);

	bool moveShapeOrderInLayer(Registry& reg, Entity e, int delta, Entity ignoreCamera,
							   const SerializationService* ser = nullptr,
							   const std::function<void(Entity, uint32_t)>& onOverride = nullptr);

	bool moveShapeToLayerEdge(Registry& reg, Entity e, bool toEnd, Entity ignoreCamera,
							  const SerializationService* ser = nullptr,
							  const std::function<void(Entity, uint32_t)>& onOverride = nullptr);
	std::string toLowerAscii(std::string s);

	void findCustomShapePositionIndices(const CustomShapeData& customData, int& outPosXIdx, int& outPosYIdx,
										bool& outHasNamedParams);

	void offsetShapeParameters(Shape& s, ShapeService& shapeSvc, vec2 deltaOffset);

	struct CustomShapeMenuEntry
	{
		std::string label;
		std::string fullPath;
	};

	std::vector<CustomShapeMenuEntry> collectProjectCustomShapes(const std::string& projectRoot);

	void renderPrimitivesSubmenu(const std::function<void(ShapeId)>& onSpawnPrimitive);

	void renderHierarchicalAssetMenuItems(const std::vector<CustomShapeMenuEntry>& entries,
										  const std::function<void(const std::string&)>& onSelect,
										  const char* emptyLabel);

	void renderCustomShapesSubmenu(const std::vector<CustomShapeMenuEntry>& entries,
								   const std::function<void(const std::string&)>& onSpawnCustomShape,
								   const std::function<void()>& onBrowse = nullptr);

	void renderShapeCreationMenuItems(vec2 spawnPos, const std::vector<CustomShapeMenuEntry>& customShapes,
									  const std::function<void(ShapeId)>& onSpawnPrimitive,
									  const std::function<void(const std::string&)>& onSpawnCustomShape,
									  const std::function<void()>& onBrowse = nullptr,
									  const std::function<void()>& onExtraCreateItems = nullptr);

	inline ImVec2 worldToImGuiScreen(const Transform& cam, float winH, vec2 worldPos)
	{
		const vec2 screen = ECS::Camera::worldPosition2DToScreenPosition(cam, worldPos);
		return ImVec2(screen.x, winH - screen.y);
	}

	inline vec2 rotateShapeLocalToWorld(vec2 center, vec2 local, float angle)
	{
		if (angle == 0.0f)
		{
			return center + local;
		}
		const float c = std::cos(angle);
		const float s = std::sin(angle);
		return vec2(center.x + c * local.x + s * local.y, center.y - s * local.x + c * local.y);
	}

	template <typename ToImGuiFn>
	inline void drawRotatedRoundedBoxOutline(ImDrawList* dl, ToImGuiFn&& toImGui, vec2 center, vec2 halfSize,
											 float angle, float radius, ImU32 col, float thickness = 1.5f)
	{
		const float hx = std::abs(halfSize.x);
		const float hy = std::abs(halfSize.y);
		const float r = std::clamp(radius, 0.0f, (std::min)(hx, hy));

		if (r <= 1e-3f)
		{
			const vec2 local[4] = {{-hx, -hy}, {hx, -hy}, {hx, hy}, {-hx, hy}};
			std::array<ImVec2, 4> pts{};
			for (int i = 0; i < 4; ++i)
			{
				pts[i] = toImGui(rotateShapeLocalToWorld(center, local[i], angle));
			}
			dl->AddPolyline(pts.data(), 4, col, ImDrawFlags_Closed, thickness);
			return;
		}

		constexpr int kArcSteps = 4;
		std::array<ImVec2, 4 * (kArcSteps + 1)> pts{};
		const vec2 cornerCenters[4] = {
			{hx - r, hy - r},
			{-(hx - r), hy - r},
			{-(hx - r), -(hy - r)},
			{hx - r, -(hy - r)},
		};
		constexpr float kHalfPi = 1.57079632679f;
		int idx = 0;
		for (int c = 0; c < 4; ++c)
		{
			const float startA = static_cast<float>(c) * kHalfPi;
			for (int step = 0; step <= kArcSteps; ++step)
			{
				const float a = startA + (kHalfPi * static_cast<float>(step) / static_cast<float>(kArcSteps));
				const vec2 local = cornerCenters[c] + vec2(std::cos(a) * r, std::sin(a) * r);
				pts[idx++] = toImGui(rotateShapeLocalToWorld(center, local, angle));
			}
		}
		dl->AddPolyline(pts.data(), idx, col, ImDrawFlags_Closed, thickness);
	}

	template <size_t N, typename ToImGuiFn>
	inline void drawRotatedPolygonOutline(ImDrawList* dl, ToImGuiFn&& toImGui, vec2 center,
										  const std::array<vec2, N>& localVerts, float angle, ImU32 col,
										  float thickness = 1.5f)
	{
		std::array<ImVec2, N> pts{};
		for (size_t i = 0; i < N; ++i)
		{
			pts[i] = toImGui(rotateShapeLocalToWorld(center, localVerts[i], angle));
		}
		dl->AddPolyline(pts.data(), static_cast<int>(N), col, ImDrawFlags_Closed, thickness);
	}

	bool drawShape2DOutline(ImDrawList* dl, const Shape& s, const Transform& cam, float winH, float clipMinX,
							float clipMaxX, float timeNow, ImU32 color, float thickness = 1.5f,
							bool drawLineEndpointDots = true);

	struct Shape2DPickResult
	{
		Entity insideEntity = INVALID_ENTITY;
		Entity edgeEntity = INVALID_ENTITY;
		float edgeDistance = 0.0f;
		Entity unboundedEntity = INVALID_ENTITY;
	};

	template <typename ForEachShapeFn>
	inline Shape2DPickResult pickShape2DAtWorld(ForEachShapeFn&& forEachShape, const ShapeService& shapes,
												vec2 worldPos, float timeNow, float edgeTol)
	{
		const auto& sdfs = shapes.getSDFs();

		auto allowsEdgeProximity = [&](const Shape& s) -> bool
		{
			if (Shape2D::getOutlineThickness(s.distanceFieldId, s.parameters) > 0.0f)
			{
				return true;
			}
			return s.distanceFieldId == DefaultShapes::Line &&
				   std::abs(s.parameters[DefaultShapes::Line::Width]) < edgeTol;
		};

		auto isLater = [](uint16_t layer, int32_t order, size_t idx, uint16_t bestLayer, int32_t bestOrder,
						  size_t bestIdx) -> bool
		{
			if (layer != bestLayer)
			{
				return layer > bestLayer;
			}
			if (order != bestOrder)
			{
				return order > bestOrder;
			}
			return idx >= bestIdx;
		};

		Shape2DPickResult result;
		result.edgeDistance = edgeTol;

		uint16_t bestInsideLayer = 0;
		int32_t bestInsideOrder = (std::numeric_limits<int32_t>::min)();
		size_t bestInsideIdx = 0;

		uint16_t bestUnboundedLayer = 0;
		int32_t bestUnboundedOrder = (std::numeric_limits<int32_t>::min)();
		size_t bestUnboundedIdx = 0;

		forEachShape(
			[&](Entity e, const Shape& s, size_t idx)
			{
				if (s.distanceFieldId >= DefaultShapes::COUNT_2D &&
					(s.distanceFieldId >= sdfs.size() || !sdfs[s.distanceFieldId]))
				{
					return;
				}

				const float dist = shapes.evaluateShape2D(s, worldPos, timeNow, 0.0f);
				if (s.distanceFieldId == DefaultShapes::SineWave)
				{
					if (dist <= 0.0f &&
						(result.unboundedEntity == INVALID_ENTITY ||
						 isLater(s.layer, s.order, idx, bestUnboundedLayer, bestUnboundedOrder, bestUnboundedIdx)))
					{
						result.unboundedEntity = e;
						bestUnboundedLayer = s.layer;
						bestUnboundedOrder = s.order;
						bestUnboundedIdx = idx;
					}
					return;
				}

				if (dist <= 0.0f)
				{
					if (result.insideEntity == INVALID_ENTITY ||
						isLater(s.layer, s.order, idx, bestInsideLayer, bestInsideOrder, bestInsideIdx))
					{
						result.insideEntity = e;
						bestInsideLayer = s.layer;
						bestInsideOrder = s.order;
						bestInsideIdx = idx;
					}
				}
				else if (dist < result.edgeDistance && allowsEdgeProximity(s))
				{
					result.edgeDistance = dist;
					result.edgeEntity = e;
				}
			});

		return result;
	}

} // namespace WeirdEngine::Tools::Shared
