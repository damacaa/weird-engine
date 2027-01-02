#pragma once

#include "scene-editor/core/EditorTypes.h"
#include "scene-editor/EditorProject.h"
#include "shared/ShapeBindingInspectorWidget.h"
#include "shared/ShapeInspectorWidget.h"
#include "UnsavedChangesPrompt.h"
#include "weird-engine/ecs/Entity.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/services/ServiceProvider.h"
#include "weird-engine/systems/SDFRenderSystem.h"
#include "weird-physics/Simulation2D.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace WeirdEngine
{
	class Scene2D;
}

namespace WeirdEngine::Tools::SceneEd
{
	struct EditorDirtyFlag
	{
		bool value = false;
		uint64_t editCount = 0;

		EditorDirtyFlag& operator=(bool dirty)
		{
			value = dirty;
			if (dirty)
			{
				++editCount;
			}
			return *this;
		}

		operator bool() const
		{
			return value;
		}
	};

	enum class ViewportGizmoHandle : uint8_t
	{
		None = 0,
		MoveFree,
		MoveX,
		MoveY,
		LineStart,
		LineEnd,
		LightDirection,
		LightRadius,
		LightConeAngle
	};

	struct EditorContext
	{
		Scene2D* scene = nullptr;
		Registry* registry = nullptr;
		ServiceProvider* services = nullptr;
		Simulation2D* simulation2D = nullptr;
		SDFRenderSystemContext* worldRenderContext = nullptr;
		SDFRenderSystemContext* uiRenderContext = nullptr;

		EditorProject project;

		std::string currentScenePath;
		EditorDirtyFlag isSceneDirty;

		// Selection state
		Entity selectedEntity = INVALID_ENTITY;
		uint32_t selectedClusterId = 0;
		uint32_t selectedGroupId = 0;
		std::unordered_set<Entity> selectedEntities;
		std::unordered_set<uint32_t> selectedClusterIds;
		bool selectIndividualClusterEntities = false;

		// Hierarchy selection range
		std::vector<HierarchyItem> visibleHierarchyItems;
		HierarchyItem shiftAnchorItem{HierarchyItemType::Entity, 0};
		bool hasShiftAnchor = false;
		HierarchyItem pendingShiftTarget{HierarchyItemType::Entity, 0};
		bool pendingShiftIsCtrl = false;
		bool hasPendingShift = false;

		// Groups
		std::vector<EditorGroup> groups;
		uint32_t nextGroupId = 1;

		// Cluster rest & reset data
		std::unordered_map<uint32_t, ClusterRestData> clusterRestData;

		// Drag state
		bool isDragging = false;
		bool dragHasMoved = false;
		bool isArrowNudging = false;
		float arrowNudgeRepeatTimer = 0.0f;
		vec2 dragStartMouseWorld{0.0f, 0.0f};
		vec2 dragStartPos{0.0f, 0.0f};
		std::unordered_map<Entity, vec2> dragEntityStartPositions;
		std::unordered_map<uint32_t, vec2> dragClusterStartPositions;
		std::unordered_map<Entity, vec2> dragEntityOffsets;
		std::unordered_map<uint32_t, vec2> dragClusterOffsets;
		ViewportGizmoHandle activeGizmoHandle = ViewportGizmoHandle::None;
		ViewportGizmoHandle hoveredGizmoHandle = ViewportGizmoHandle::None;
		Entity gizmoTargetEntity = INVALID_ENTITY;
		vec2 dragHandleStartPos{0.0f, 0.0f};
		vec2 dragHandleOffset{0.0f, 0.0f};

		// Box select state
		bool isBoxSelecting = false;
		vec2 boxSelectStartWorld{0.0f, 0.0f};
		vec2 boxSelectCurrentWorld{0.0f, 0.0f};
		std::unordered_set<Entity> boxSelectBaseEntities;
		std::unordered_set<uint32_t> boxSelectBaseClusterIds;

		// Camera control state
		bool middleWasDown = false;

		// Grid & Snapping
		bool gridEnabled = true;
		bool gridSnap = false;
		float gridSize = 1.0f;

		// Simulation state
		bool isSimulating = false;
		bool hasSnapshot = false;
		float playGravity = -9.8f;
		float playDamping = 0.001f;

		// UI Panel Layout
		float menuBarHeight = 26.0f;
		static constexpr float LEFT_PANEL_WIDTH = 320.0f;
		static constexpr float RIGHT_PANEL_WIDTH = 340.0f;
		static constexpr float BOTTOM_BAR_HEIGHT = 38.0f;

		// Asset Browser Filter & Selected Project Asset
		int assetFilterType = 0; // 0 = All, 1 = Clusters, 2 = Shapes
		char assetSearchBuf[64] = "";
		char sceneSearchBuf[64] = "";
		char hierarchySearchBuf[64] = "";
		std::filesystem::path selectedAssetPath;
		AssetInfo::Type selectedAssetType = AssetInfo::Type::Other;

		// Inspector text buffers
		char entityNameBuf[64] = "";
		char clusterNameBuf[64] = "";
		uint32_t clusterNameEditId = 0;
		bool clusterNameConflict = false;
		char newTagBuf[64] = "";
		uint32_t renamingGroupId = 0;
		char renameGroupBuf[128] = "";
		Entity layerEditEntity = INVALID_ENTITY;
		int layerEditValue = 0;
		int multiSelectShapeLayer = 0;
		Shared::ShapeInspectorState shapeInspectorState;
		Shared::ShapeBindingPickRequest bindingPick;

		// Materials editor state
		bool selectMaterialsTab = false;
		int selectedMaterialSlot = 0;
		vec4 copiedMaterialColor = vec4(1.0f);
		bool hasCopiedMaterialColor = false;

		// Asset creation & tool launch state
		char newClusterNameBuf[64] = "NewCluster";
		char newShapeNameBuf[64] = "NewShape";
		bool openNewClusterModal = false;
		bool openNewShapeModal = false;
		bool openConvertGroupToClusterModal = false;
		uint32_t convertGroupTargetId = 0;
		char convertGroupClusterNameBuf[64] = "";
		bool convertGroupReplaceInScene = true;
		bool convertGroupOpenInEditor = false;

		// Missing asset detection & repair
		std::vector<MissingAssetEntry> missingAssets;
		std::vector<MissingShapeAssetRef> missingShapeAssetRefs;
		bool openMissingAssetsModal = false;
		bool relinkReloadClusters = true;

		// File dialog states
		Tools::UnsavedChangesPrompt unsavedPrompt;

		// Asset hot-reloading
		std::chrono::steady_clock::time_point lastAssetPollTime = std::chrono::steady_clock::now();
		std::unordered_map<std::string, std::filesystem::file_time_type> clusterAssetWriteTimes;

		// Viewport Creation Context Menu
		bool openViewportContextMenu = false;
		vec2 contextMenuWorldPos{0.0f, 0.0f};

		// Helper queries
		bool isEntitySelected(Entity e) const
		{
			return selectedEntity == e || selectedEntities.count(e) > 0;
		}

		bool isClusterSelected(uint32_t cId) const
		{
			return selectedClusterId == cId || selectedClusterIds.count(cId) > 0;
		}

		bool isGroupSelected(uint32_t gId) const
		{
			return selectedGroupId == gId;
		}

		bool hasSelectedAsset() const
		{
			return !selectedAssetPath.empty() &&
				   (selectedAssetType == AssetInfo::Type::Cluster || selectedAssetType == AssetInfo::Type::CustomShape);
		}

		void clearSelectedAsset()
		{
			selectedAssetPath.clear();
			selectedAssetType = AssetInfo::Type::Other;
		}

		bool hasSelection() const
		{
			return selectedEntity != INVALID_ENTITY || selectedClusterId != 0 || selectedGroupId != 0 ||
				   !selectedEntities.empty() || !selectedClusterIds.empty();
		}

		void clearDragState()
		{
			isDragging = false;
			dragHasMoved = false;
			isArrowNudging = false;
			arrowNudgeRepeatTimer = 0.0f;
			dragEntityStartPositions.clear();
			dragClusterStartPositions.clear();
			dragEntityOffsets.clear();
			dragClusterOffsets.clear();
			activeGizmoHandle = ViewportGizmoHandle::None;
			gizmoTargetEntity = INVALID_ENTITY;
			dragHandleStartPos = vec2(0.0f);
			dragHandleOffset = vec2(0.0f);
		}

		void clearBoxSelectState()
		{
			isBoxSelecting = false;
			boxSelectBaseEntities.clear();
			boxSelectBaseClusterIds.clear();
		}

		void clearBindingPickState()
		{
			bindingPick = {};
		}

		void deselectAll()
		{
			selectedEntities.clear();
			selectedClusterIds.clear();
			selectedEntity = INVALID_ENTITY;
			selectedClusterId = 0;
			selectedGroupId = 0;
			clearSelectedAsset();
			hoveredGizmoHandle = ViewportGizmoHandle::None;
			clearDragState();
			clearBindingPickState();
			hasShiftAnchor = false;
		}

		EditorGroup* findGroup(uint32_t gId)
		{
			for (auto& g : groups)
			{
				if (g.id == gId)
					return &g;
			}
			return nullptr;
		}

		const EditorGroup* findGroup(uint32_t gId) const
		{
			for (const auto& g : groups)
			{
				if (g.id == gId)
					return &g;
			}
			return nullptr;
		}
	};
} // namespace WeirdEngine::Tools::SceneEd
