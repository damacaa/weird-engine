#pragma once

#include "scene-editor/core/EditorContext.h"
#include "shared/AsyncFileDialog.h"
#include "UndoHistory.h"
#include "weird-renderer/components/Light2DComponent.h"
#include <functional>
#include <json/json.h>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace WeirdEngine::Tools::SceneEd
{
	struct WorldPickResult
	{
		enum class Kind
		{
			None,
			Entity,
			Cluster
		};

		Kind kind = Kind::None;
		Entity entity = INVALID_ENTITY;
		uint32_t clusterId = 0;
		bool isDirectInside = false;
	};

	class SceneOperations
	{
	public:
		explicit SceneOperations(EditorContext& context);
		~SceneOperations();

		// Scene file I/O
		void newScene();
		void requestNewScene();
		void openLoadSceneDialog();
		void requestOpenLoadSceneDialog();
		void openSaveSceneDialog();
		void saveScenePrompt();
		void loadScene(const std::string& path);
		bool loadLastSceneForProject();
		void requestLoadScene(const std::string& path);
		void saveScene(const std::string& path);
		void pollFileActions();
		void confirmIfDirty(std::function<void()> action);
		void saveBeforeProceed(std::function<void()> action);
		void renderUnsavedChangesModal();

		// Spawning
		Entity spawnDefaultShape(uint16_t shapeType, vec2 pos);
		Entity spawnCustomShape(const std::string& assetPath, vec2 pos);
		Entity spawnEmptyEntity(vec2 pos);
		Entity spawnLight2D(Light2DType type, vec2 pos);
		void spawnCluster(const std::string& assetPath, vec2 pos);
		vec2 getCameraCenterWorld() const;

		// Entity / Shape manipulation
		void offsetShapeParameters(Shape& s, vec2 delta);
		vec2 getShapePosition(const Shape& s, Entity e) const;
		vec2 getEntityPosition(Entity e) const;
		void setEntityPosition(Entity e, vec2 newPos);
		vec2 getLineEndpoint(Entity e, int endpointIndex) const;
		void setLineEndpoint(Entity e, int endpointIndex, vec2 newPos);

		// Shape layers & evaluation ordering
		std::vector<Entity> getShapesInLayer(uint16_t layer) const;
		std::vector<uint16_t> getUsedShapeLayers() const;
		void setShapeLayer(Entity e, uint16_t newLayer);
		void moveShapeOrderInLayer(Entity e, int delta);
		void moveShapeToLayerEdge(Entity e, bool toEnd);
		void reorderShapeRelativeTo(Entity srcEntity, Entity dstEntity, bool insertAfter);
		void normalizeLayerOrders(uint16_t layer);
		uint32_t getEntityGroupId(Entity e) const;

		// Cluster manipulation
		std::filesystem::path resolveClusterPath(const std::string& assetPath) const;
		vec2 computeClusterCentroid(const ClusterInstance& cluster) const;
		ClusterRestData& getOrCreateClusterRestData(const ClusterInstance& cluster);
		void resetClusterShapeAtPosition(ClusterInstance& cluster, vec2 targetPos);
		void resetClusterShapeAtCurrentCentroid(ClusterInstance& cluster);
		void setClusterPosition(uint32_t cId, vec2 newPos);
		bool reloadCluster(uint32_t clusterId, bool markSceneDirty = true);
		int reloadClustersFromAsset(const std::string& assetPath, bool markSceneDirty = true);
		int reloadAllClusters();
		bool reloadCustomShape(const std::string& assetPath);
		void notifyShapeReloaded(ShapeId id);

		// Missing assets detection & repair
		void refreshMissingAssets(bool recomputeSuggestions = false);
		size_t getMissingAssetCount() const;
		bool isClusterAssetMissing(uint32_t clusterId) const;
		std::string getMissingShapeAssetPath(Entity e, bool isUIShape = false) const;
		void requestOpenMissingAssetsModal();
		void openBrowseMissingAssetDialog(MissingAssetKind kind, const std::string& originalAssetPath);
		bool relinkMissingAsset(MissingAssetKind kind, const std::string& originalAssetPath,
								const std::string& newAssetPath, bool reloadClusters = true);
		int relinkAllSuggestedMissingAssets(bool reloadClusters = true);
		bool unlinkMissingAsset(MissingAssetKind kind, const std::string& originalAssetPath);

		// Grouping
		EditorGroup* findGroup(uint32_t gId);
		EditorGroup& createGroup(const std::string& name = "New Group");
		void groupSelected();
		void ungroupSelected();
		bool canGroupSelected() const;
		bool canConvertGroupToCluster(uint32_t gId) const;
		void requestConvertGroupToCluster(uint32_t gId);
		std::filesystem::path resolveUniqueClusterAssetPath(std::string name) const;
		std::filesystem::path convertGroupToCluster(uint32_t gId, const std::string& clusterName,
													bool replaceInScene = true);
		bool isEntityInAnyGroup(Entity e) const;
		bool isClusterInAnyGroup(uint32_t cId) const;
		void addEntityToGroup(uint32_t gId, Entity e);
		void addClusterToGroup(uint32_t gId, uint32_t cId);
		void removeFromAllGroups(Entity e);
		void removeClusterFromAllGroups(uint32_t cId);
		void cleanGroups();

		// Constraints
		void syncConstraintClusterMembership(Entity constraintEnt, Entity entA, Entity entB);
		void syncAllConstraintsClusterMembership();

		// Selection & editing commands
		void deleteSelected();
		void duplicateSelected();
		void copySelected();
		void cutSelected();
		bool canPaste() const;
		void pasteClipboard(const vec2* targetWorldCenter = nullptr);
		vec2 getSelectedPosition() const;
		void setSelectedPosition(vec2 newPos);

		// Picking & selection helpers
		WorldPickResult hitTestAtWorld(vec2 worldPos, float worldPerPixel = 0.0f) const;
		Entity pickTransformEntityAtWorld(vec2 worldPos, float worldPerPixel = 0.0f) const;
		Entity pickShapeEntityAtWorld(vec2 worldPos, float worldPerPixel = 0.0f,
									  Entity preferExclude = INVALID_ENTITY) const;
		bool getEntityWorldBounds(Entity e, vec2& outMin, vec2& outMax) const;
		bool doesEntityOverlapWorldBox(Entity e, vec2 boxMin, vec2 boxMax) const;
		void selectInWorldBox(vec2 boxMin, vec2 boxMax, const std::unordered_set<Entity>& baseEntities,
							  const std::unordered_set<uint32_t>& baseClusterIds);
		void pickAtWorld(vec2 worldPos);
		void selectEntity(Entity e, bool multiSelect = false);
		void selectCluster(uint32_t cId, bool multiSelect = false);
		void selectGroup(uint32_t gId);
		void selectItem(const HierarchyItem& item, bool multiSelect);
		void handleHierarchyItemClick(const HierarchyItem& item);
		void applyRangeSelection(const HierarchyItem& fromItem, const HierarchyItem& toItem,
								 bool keepExistingSelection);
		void deselectAll();

		// Simulation
		void toggleSimulation();

		// Formatting
		std::string formatEntityLabel(Entity e, const ClusterInstance* parentCluster = nullptr) const;

		// Undo / Redo
		bool canUndo() const;
		bool canRedo() const;
		void undo();
		void redo();
		void resetUndoBaseline(bool dirty = false);
		void syncUndoStateIfChanged();
		void noteViewportDragState(bool isDragging);
		void syncUndoStateAfterUI();

	private:
		struct SceneUndoState
		{
			nlohmann::json sceneJson;
			std::vector<EditorGroup> groups;
			uint32_t nextGroupId = 1;
			std::unordered_map<uint32_t, ClusterRestData> clusterRestData;
			std::vector<MissingShapeAssetRef> missingShapeAssetRefs;
			float playGravity = -9.8f;
			float playDamping = 0.001f;

			Entity selectedEntity = INVALID_ENTITY;
			uint32_t selectedClusterId = 0;
			uint32_t selectedGroupId = 0;
			std::unordered_set<Entity> selectedEntities;
			std::unordered_set<uint32_t> selectedClusterIds;
		};

		bool captureSelectionPayload(nlohmann::json& outJson, vec2& outAnchor) const;
		void instantiateSelectionPayload(const nlohmann::json& j, vec2 deltaOffset);
		std::string makeUniqueEntityName(const std::string& baseName) const;
		std::string makeUniqueClusterName(const std::string& baseName) const;
		static bool statesEquivalent(const SceneUndoState& a, const SceneUndoState& b);
		bool hasPendingEditorEdit() const;
		void flushDesignPhysicsSync();
		void resetSceneContents();
		SceneUndoState captureUndoState() const;
		void applyUndoState(const SceneUndoState& state);

		enum class FileDialogTag
		{
			OpenScene,
			SaveScene,
			BrowseMissingCluster,
			BrowseMissingShape
		};

		EditorContext& m_ctx;
		Tools::Shared::AsyncFileDialogQueue<FileDialogTag> m_fileDialogs;
		Tools::UndoHistory<SceneUndoState> m_undoHistory;
		SceneUndoState m_committedState;
		uint64_t m_lastSyncedEditCount = 0;
		bool m_hasCommittedState = false;
		bool m_pendingUndoSync = false;
		bool m_wasAnyImGuiItemActive = false;
	};
} // namespace WeirdEngine::Tools::SceneEd
