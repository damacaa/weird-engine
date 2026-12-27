#pragma once

#include "weird-engine/ecs/Entity.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace WeirdEngine::Tools::SceneEd
{
	using glm::vec2;
	using glm::vec3;
	using glm::vec4;

	enum class HierarchyItemType
	{
		Entity,
		Cluster,
		Group
	};

	struct HierarchyItem
	{
		HierarchyItemType type = HierarchyItemType::Entity;
		uint32_t id = 0;

		bool operator==(const HierarchyItem& other) const
		{
			return type == other.type && id == other.id;
		}
	};

	struct EditorGroup
	{
		uint32_t id = 0;
		std::string name = "New Group";
		std::vector<Entity> entities;
		std::vector<uint32_t> clusterIds;
	};

	struct ClusterEntityMaterialDefaults
	{
		bool hasShape = false;
		uint16_t shapeMaterial = 0;
		bool hasDot = false;
		uint16_t dotMaterial = 0;
		bool hasText = false;
		uint16_t textMaterial = 0;
	};

	struct ClusterRestData
	{
		std::vector<vec2> restOffsets;
		std::vector<float> restRotations;
		std::unordered_map<Entity, ClusterEntityMaterialDefaults> sourceMaterialsBySourceId;
		std::vector<ClusterEntityMaterialDefaults> sourceMaterialsByIndex;
		bool hasAssetMaterialDefaults = false;
	};

	enum class MissingAssetKind
	{
		Cluster,
		CustomShape
	};

	struct MissingShapeAssetRef
	{
		Entity entity = INVALID_ENTITY;
		bool isUIShape = false;
		std::string assetPath;
	};

	struct MissingAssetEntry
	{
		MissingAssetKind kind = MissingAssetKind::Cluster;
		std::string assetPath;
		std::vector<uint32_t> affectedClusterIds;
		std::vector<Entity> affectedEntities;
		std::vector<std::string> affectedLabels;
		std::string selectedReplacementPath;
		bool isAutoSuggested = false;
	};
} // namespace WeirdEngine::Tools::SceneEd
