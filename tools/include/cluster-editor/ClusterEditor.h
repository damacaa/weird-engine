#pragma once

#include <weird-engine.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <SDL3/SDL_dialog.h>

#include "shared/ShapeBindingInspectorWidget.h"
#include "shared/ShapeEditorUtils.h"
#include "shared/ShapeInspectorWidget.h"
#include "ToolsSession.h"
#include "UndoHistory.h"
#include "UnsavedChangesPrompt.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-physics/components/DistanceConstraint.h"
#include "weird-physics/components/Spring.h"
#include "weird-physics/SimulationID.h"
#include <chrono>
#include <filesystem>
#include <glm/gtx/norm.hpp>

namespace WeirdEngine::Tools
{
	class ClusterEditor : public Scene2D
	{
	public:
		ClusterEditor();

		~ClusterEditor() override;

		Registry* m_tempRegistry = nullptr;
		ServiceProvider* m_tempSvc = nullptr;

	private:
		enum class LeftAction
		{
			None,
			DragBalls,
			DragLink,
			DragShape,
			BoxSelect,
			PaintStroke
		};

		enum class ToolMode
		{
			Select = 0,
			Add = 1,
			Spring = 2,
			Distance = 3,
			Paint = 4
		};

		enum class SideTab : int
		{
			Inspector = 0,
			Shapes = 1,
			Links = 2,
			Cluster = 3
		};

		enum class GridMode
		{
			Off,
			Square,
			Hex
		};

		enum class LinkType
		{
			Spring,
			Distance
		};

		enum class LinkFilterMode
		{
			All,
			Springs,
			Distance
		};

		struct DraggedBallEntry
		{
			Entity entity = INVALID_ENTITY;
			vec2 startPos{0.0f};
			bool wasFixed = false;
			bool keepFixed = false;
		};

		struct BallInfo
		{
			Entity entity = INVALID_ENTITY;
			SimulationID simulationId = INVALID_SIMULATION_ID;
		};

		struct DistanceLink
		{
			Entity a = INVALID_ENTITY;
			Entity b = INVALID_ENTITY;
			SimulationID simulationIdA = INVALID_SIMULATION_ID;
			SimulationID simulationIdB = INVALID_SIMULATION_ID;
			float restDistance = 0.0f;
			LinkType type = LinkType::Spring;
			Entity constraintEntity = INVALID_ENTITY;
		};

		static constexpr uint16_t BOUNDARY_LAYER = 65530;

		std::vector<BallInfo> m_balls;
		std::vector<DistanceLink> m_links;
		std::vector<Entity> m_shapes;
		Entity m_selectedShape = INVALID_ENTITY;
		Entity m_boundaryOutside = INVALID_ENTITY;
		Entity m_boundaryInside = INVALID_ENTITY;
		std::vector<Entity> m_selectedLinkConstraints;

		Shared::ShapeInspectorState m_shapeInspectorState;
		Shared::ShapeBindingPickRequest m_bindingPick;
		int m_newBuiltinShapeType = 0;
		char m_shapeNameBuf[64] = {};
		Entity m_shapeNameEntity = INVALID_ENTITY;
		std::chrono::steady_clock::time_point m_lastShapePollTime = std::chrono::steady_clock::now();

		std::vector<Entity> m_selectedBalls;
		std::vector<DraggedBallEntry> m_draggedBalls;
		Entity m_constraintStartBall = static_cast<Entity>(-1);
		Entity m_draggedLinkConstraint = static_cast<Entity>(-1);
		Entity m_uiHoveredLink = static_cast<Entity>(-1);
		Entity m_uiHoveredShape = INVALID_ENTITY;
		float m_linkDragStartX = 0.0f;
		float m_linkDragStartDist = 0.0f;
		bool m_modifyPressPending = false;
		bool m_modifyDragActive = false;
		Entity m_modifyPressedLink = static_cast<Entity>(-1);
		float m_modifyPressMouseX = 0.0f;
		float m_modifyPressMouseY = 0.0f;
		bool m_rightWasDown = false;
		bool m_rightDidDrag = false;
		vec2 m_rightPressMousePx{0.0f};
		vec2 m_rightPressWorldPos{0.0f};
		bool m_openViewportContextMenu = false;
		vec2 m_contextMenuWorldPos{0.0f};
		std::vector<Shared::CustomShapeMenuEntry> m_cachedCustomShapeEntries;
		bool m_hasPendingCustomShapePos = false;
		vec2 m_pendingCustomShapePos{0.0f};
		bool m_middleWasDown = false;
		bool m_gravityEnabled = true;
		bool m_isSimulating = false;
		float m_playGravity = -10.0f;
		float m_playDamping = 0.01f;

		struct ClusterSnapshotState
		{
			std::vector<BallInfo> balls;
			std::vector<DistanceLink> links;
			std::vector<Entity> shapes;
			std::vector<Entity> selectedBalls;
			Entity selectedShape = INVALID_ENTITY;
			std::unordered_map<Entity, std::string> names;
			std::unordered_map<Entity, std::vector<std::string>> tags;
		};

		struct ClusterUndoState
		{
			nlohmann::json sceneJson;
			std::vector<size_t> selectedBallIndices;
			int selectedShapeIndex = -1;
			std::vector<size_t> selectedLinkIndices;
		};

		UndoHistory<ClusterUndoState> m_undoHistory;
		ClusterUndoState m_pendingBallDragUndo;
		bool m_hasPendingBallDragUndo = false;
		bool m_dragHasMoved = false;
		vec2 m_dragStartMouseWorld{0.0f};
		vec2 m_dragPrimaryOffset{0.0f};
		bool m_resizedLinksDuringBallDrag = false;
		Entity m_draggedShape = INVALID_ENTITY;
		float m_dragShapeStartParams[8] = {};
		ClusterUndoState m_pendingShapeDragUndo;
		bool m_hasPendingShapeDragUndo = false;
		bool m_draggingBoundShapeHint = false;
		vec2 m_boxSelectStartWorld{0.0f};
		vec2 m_boxSelectCurrentWorld{0.0f};
		std::vector<Entity> m_boxSelectBaseBalls;
		ClusterUndoState m_pendingPaintUndo;
		bool m_paintChangedAny = false;
		ClusterUndoState m_pendingLinkDragUndo;
		bool m_hasPendingLinkDragUndo = false;
		ClusterUndoState m_uiDragUndoState;
		bool m_hasUiDragUndo = false;

		ClusterSnapshotState m_playSnapshot;
		bool m_hasPlaySnapshot = false;
		ClusterSnapshotState m_manualSnapshot;
		bool m_hasManualSnapshot = false;
		GridMode m_grid = GridMode::Off;
		LeftAction m_leftAction = LeftAction::None;
		int m_selectedMaterial = 1;

		ToolMode m_toolMode = ToolMode::Select;
		SideTab m_activeSideTab = SideTab::Inspector;
		int m_requestedSideTab = -1;

		// ImGui editor UI state
		char m_fileNameBuf[128] = "cluster";
		char m_tagBuf[128] = {};
		char m_newTagBuf[128] = {};
		char m_linkDistInputBuf[32] = {};
		char m_linkStiffInputBuf[32] = {};
		Entity m_syncedLinkPrimary = static_cast<Entity>(-1);
		size_t m_syncedLinkSelCount = 0;
		float m_syncedLinkDist = -1.0f;
		float m_syncedLinkK = -1.0f;
		LinkFilterMode m_linkFilter = LinkFilterMode::All;
		Entity m_tagBufferEntity = static_cast<Entity>(-1);
		float m_menuBarHeight = 0.0f;
		bool m_cameraCentered = false;
		bool m_showControls = false;
		vec3 m_cameraPosition{0.0f, 0.0f, 35.0f};
		bool m_distTextActive = false;
		bool m_stiffTextActive = false;

		inline static std::mutex s_liveClusterMutex;
		inline static std::unordered_set<ClusterEditor*> s_liveClusterEditors;

		static bool isLiveEditor(ClusterEditor* editor)
		{
			return editor != nullptr && s_liveClusterEditors.count(editor) > 0;
		}

		// Scene file state
		std::string m_currentFilePath;
		bool m_suppressRecentForCurrentFile = false;
		std::mutex m_fileMutex;
		std::string m_pendingLoadPath;
		std::string m_pendingSavePath;
		std::string m_pendingCustomShapePath;
		bool m_pendingSaveCancelled = false;
		bool m_pendingNewCluster = false;
		UnsavedChangesPrompt m_unsavedPrompt;

		// Relaxation state
		bool m_isRelaxing = false;
		bool m_relaxationStable = false;
		int m_relaxationStableFrames = 0;
		int m_relaxationStepCount = 0;
		float m_relaxationMaxDrift = 0.0f;
		float m_repulsionStrength = 6.0f;
		float m_relaxationSpeed = 1.0f;
		std::unordered_map<Entity, vec2> m_relaxationVelocities;

		// Cluster rotation UI state
		bool m_isRotatingDrag = false;
		bool m_hasRotateUndo = false;
		ClusterUndoState m_rotateUndoState;
		float m_rotateDragAngleDeg = 0.0f;
		vec2 m_rotateStartCenter = vec2(0.0f);
		std::vector<vec2> m_rotateStartPositions;

		static constexpr float BALL_WORLD_RADIUS = 0.5f;
		static constexpr float BALL_DIAMETER = BALL_WORLD_RADIUS * 2.0f;
		static constexpr float BALL_HIT_RADIUS = 0.56f;
		static constexpr float BALL_CORE_RADIUS = 0.28f;
		static constexpr float BALL_PICK_MIN_PIXELS = 8.0f;
		static constexpr float LINK_PICK_PIXELS = 10.0f;
		static constexpr float LINK_PICK_MAX_WORLD = 0.45f;
		static constexpr float MODIFY_DRAG_THRESHOLD_PX = 4.0f;
		static constexpr float MIN_LINK_DISTANCE = 0.25f;
		static constexpr float MAX_LINK_DISTANCE = 25.0f;

		static constexpr float minAllowedLinkDistance(LinkType type)
		{
			return (type == LinkType::Distance) ? BALL_DIAMETER : MIN_LINK_DISTANCE;
		}
		static constexpr float STIFFNESS_MIN = 0.001f;
		static constexpr float STIFFNESS_MAX = 1.0f;
		static constexpr float SPRING_STIFFNESS = 0.15f;
		static constexpr float CONSTRAINT_STIFFNESS = 0.95f;
		static constexpr float GRID_CELL = 1.0f;
		static constexpr float HEX_ROW_HEIGHT = GRID_CELL * 0.86602540378f;
		static constexpr float CAMERA_MIN_DISTANCE = 5.0f;
		static constexpr float CAMERA_MAX_DISTANCE = 300.0f;
		static constexpr float CAMERA_ZOOM_STEP = 0.12f;
		static constexpr float PANEL_WIDTH = 340.0f;
		static constexpr float TOP_BAR_HEIGHT = 38.0f;
		static constexpr float BOTTOM_BAR_HEIGHT = 38.0f;

		float viewportWidth() const
		{
			const int winW = Display::width > 0 ? Display::width : 1280;
			return (std::max)(1.0f, static_cast<float>(winW) - PANEL_WIDTH);
		}

		float viewportTop() const
		{
			return m_menuBarHeight + TOP_BAR_HEIGHT;
		}

		float viewportBottom() const
		{
			const int winH = Display::height > 0 ? Display::height : 800;
			return (std::max)(viewportTop() + 1.0f, static_cast<float>(winH) - BOTTOM_BAR_HEIGHT);
		}

		static bool isValidEntityId(Entity e)
		{
			return e != static_cast<Entity>(-1) && e != INVALID_ENTITY;
		}

		void onStart(Registry& registry, ServiceProvider& services) override;

		void onDestroy(Registry& registry, ServiceProvider& services) override;

		void onUpdate(Registry& registry, ServiceProvider& services) override;

		void handleImGuiShortcuts();

		void onCustomUI(Registry& registry, ServiceProvider& services) override;

		// -----------------------------------------------------------------------
		// ImGui editor UI
		// -----------------------------------------------------------------------

		void renderMenuBar();

		void renderModeToolbar();

		void renderBottomBar();

		void renderClustersSection();

		void renderEmptyInspector();

		void renderSidePanel();

		void renderViewportContextMenu();

		void renderControlsWindow();

		static float stiffnessToNormalizedLog(float k);

		static ImU32 stiffnessToColor(float k, uint8_t alpha = 255);

		static void formatFloatCompact(char* buf, size_t bufSize, float value, int maxDecimals = 5);

		static void drawDashedLine(ImDrawList* drawList, ImVec2 a, ImVec2 b, ImU32 color, float thickness,
								   float dashLen = 8.0f, float gapLen = 5.0f);

		float getLinkStiffness(const DistanceLink& link) const;

		float getLinkCurrentDistance(const DistanceLink& link) const;

		bool hasTransform(Entity e) const;

		void renderSceneOverlay();

		bool isCtrlHeld() const;

		bool isShiftHeld() const;

		void drawShapeOutlineOverlay(ImDrawList* drawList, const Transform& cam, Entity e, ImU32 color,
									 float thickness) const;

		void renderSelectionOverlay(ImDrawList* drawList);

		void renderBallDragOverlay(ImDrawList* drawList) const;

		void renderRotatePivotOverlay(ImDrawList* drawList) const;

		void renderGridOverlay(ImDrawList* drawList);

		ImVec2 worldToImGuiScreen(const Transform& cam, vec2 world) const;

		ImU32 materialToImColor(uint16_t materialId, uint8_t alpha = 255) const;

		static void drawTextPill(ImDrawList* drawList, ImVec2 pos, ImU32 bgCol, ImU32 borderCol, ImU32 textCol,
								 const char* text);

		void renderFixedPinsOverlay(ImDrawList* drawList);

		void drawLinkRestExtentTicks(ImDrawList* drawList, ImVec2 sa, ImVec2 sb, float restDist, float worldPerPx,
									 ImU32 color) const;

		void drawLinkSegment(ImDrawList* drawList, const Transform& cam, const DistanceLink& link, float worldPerPx,
							 bool isModifyMode, bool isSelected, bool isHovered, bool dimUnselected) const;

		void renderLinksOverlay(ImDrawList* drawList);

		void renderStiffnessLegendOverlay(ImDrawList* drawList) const;

		void renderPendingConstraintOverlay(ImDrawList* drawList);

		void renderToolHoverOverlay(ImDrawList* drawList);

		void renderSimulationBannerOverlay(ImDrawList* drawList);

		void renderMaterialsSection();

		std::string ballLabel(Entity entity, SimulationID simId) const;

		void rebuildLinkConstraint(DistanceLink& link, LinkType newType, float springStiffness);

		bool isLinkSelected(Entity constraintEntity) const;

		void clearLinkSelection();

		bool isBallSelected(Entity e) const;

		Entity primarySelectedBall() const;

		bool hasAnySelection() const;

		void requestSideTab(SideTab tab);

		void clearBallSelection();

		void clearShapeSelection();

		void clearAllSelection();

		void selectSingleBall(Entity e);

		void toggleBallSelection(Entity e);

		void selectAllBalls();

		void selectShape(Entity shapeEnt);

		void selectSingleLink(Entity constraintEntity);

		void toggleLinkSelection(Entity constraintEntity);

		void pruneSelections();

		void deleteSelectedBalls();

		void pruneLinkSelection();

		std::vector<size_t> collectSelectedLinkIndices();

		void selectLinksByFilter(LinkFilterMode filter);

		void selectSpringsBySimilarStiffness(float referenceK);

		void deleteSelectedLinks();

		void renderSelectedBallsInspector();

		void renderSelectedLinkInspector();

		void renderLinksTab();

		void renderWebFileSection();

		void renderStatsSection();

		const char* gridModeName() const;

		void focusCameraOn(vec2 worldCenter, float distanceZ);

		void centerCameraOnSceneView();

		void frameCluster();

		bool collectBallPositionsAndCentroid(std::vector<vec2>& outPositions, vec2& outCenter) const;

		void writeBallPositionsToECS(const std::vector<vec2>& positions);

		void applyRotationFromPositions(const std::vector<vec2>& sourcePositions, vec2 center, float angleDeg);

		void rotateClusterByDegrees(float angleDeg);

		void resetRotateDragState();

		void centerClusters(bool recordUndo = false);

		void startRelaxation();

		void centerAndRelaxClusters();

		bool isBallFixed(Entity ent) const;

		struct ConflictStats
		{
			size_t strainedLinks = 0;
			size_t overlappingPairs = 0;
			float maxError = 0.0f;
		};

		ConflictStats computeConstraintConflictStats() const;

		void applyAllCurrentDistances(bool recordUndo);

		void relaxConstraintDistances();

		void minimizeConstraintDistances();

		void solveDistanceLayout(bool minimizeMode);

		void stepRelaxation(float deltaTime);

		void fitClustersToGrid();

		void snapBallToGrid(const BallInfo& ball);

		ClusterSnapshotState captureClusterState() const;

		void applyClusterState(const ClusterSnapshotState& s);

		void toggleSimulation();

		void setSimulation(bool enable);

		void takeManualSnapshot();

		void restoreManualSnapshot();

		bool canUndo() const;

		bool canRedo() const;

		void clearUndoHistory();

		ClusterUndoState captureUndoState() const;

		void commitUndoState(const ClusterUndoState& snapshot);

		void pushUndoState();

		void undo();

		void redo();

		Entity createBallEntity(vec2 pos, unsigned int materialId, bool isFixed);

		Entity createConstraintComponentEntity(Entity a, Entity b, LinkType type, float restDistance, float stiffness);

		void syncResourceBasePath(const std::string& hintFilePath = "");

		void rebuildShapesOrder();

		void rebuildTrackedEntitiesFromRegistry();

		void destroyClusterEntities();

		void applyUndoState(const ClusterUndoState& state);

		void applyGravitySettings();

		void applyLinkDistance(DistanceLink& link);

		bool resizeLinkToCurrentDistance(DistanceLink& link);

		void resizeLinksForBall(Entity ball, const std::unordered_set<Entity>* ignoreOtherSet = nullptr);

		void removeLinkAt(size_t index);

		void removeBall(Entity e);

		// -----------------------------------------------------------------------
		// Scene files
		// -----------------------------------------------------------------------

		void clearCluster();

		bool isClusterDirty() const;

		void markClusterClean();

		void confirmIfDirty(std::function<void()> action);

		void confirmLeaveCluster(std::function<void()> proceed);

		void saveBeforeProceed(std::function<void()> proceed);

		void requestNewCluster();

		void requestOpenLoadFileDialog();

		void requestLoadCluster(const std::string& path, bool addToRecent = true);

		void renderUnsavedChangesModal();

		void saveCluster();

		void saveClusterTo(const std::string& path);

		std::string getDefaultDialogDirectory() const;

		void openLoadFileDialog();

		void openSaveFileDialog();

		void openCustomShapeDialog();

		void pollFileActions();

#ifndef __EMSCRIPTEN__
		static void SDLCALL onOpenCustomShapeCallback(void* userdata, const char* const* filelist, int filter);

		static void SDLCALL onOpenFileCallback(void* userdata, const char* const* filelist, int filter);

		static void SDLCALL onSaveFileCallback(void* userdata, const char* const* filelist, int filter);
#endif
		std::string currentFileName() const;

		void saveClusterFromName();

		void loadClusterFromName();

		void removeFallenBalls();

		void spawnBallAt(vec2 worldPos);

		void spawnBallAtMouse();

		vec2 getMouseWorldPosition();

		bool gridEnabled() const;

		vec2 snapToGrid(vec2 pos, Entity exclude = static_cast<Entity>(-1));

		vec2 snapToSquareGrid(vec2 pos, Entity exclude);

		// Hex grid centers use an odd-r offset layout: rows are spaced by
		// sqrt(3)/2 cells and every other row is offset by half a cell.
		vec2 hexCellCenter(int col, int row) const;

		vec2 nearestHexCellCenter(vec2 pos) const;

		vec2 snapToHexGrid(vec2 pos, Entity exclude);

		bool isCellOccupied(vec2 cell, Entity exclude) const;

		float minBallDistanceSqToOthers(vec2 pos, Entity excludeBall) const;

		vec2 projectOutOfBalls(vec2 pos, vec2 fallbackFrom, Entity excludeBall, int sweeps = 12) const;

		vec2 resolveBallDragNonOverlap(vec2 candidate, vec2 fallbackFrom, Entity excludeBall) const;

		vec2 computeNonOverlappingPlacement(vec2 worldPos, vec2 fallbackFrom, Entity excludeBall);

		bool isMouseInViewport() const;

		void togglePinSelectedOrHovered();

		void handleCameraInput();

		void zoomCamera(float steps);

		void panCamera(vec2 screenDelta);

		void handleRightMouseInput();

		void handleLeftMouseInput();

		void handleDeleteKey();

		void handleConstraintClick();

		Entity pickBallAtMouse(float* outDistance = nullptr);

		Entity pickShapeAtMouse();

		void pickViewportTarget(Entity& outBall, int& outLinkIdx, Entity& outShape);

		bool linkExists(Entity a, Entity b);

		void addConstraintLink(Entity a, Entity b, LinkType type);

		void removeConstraintLink(Entity a, Entity b);

		DistanceLink* findLinkByConstraint(Entity constraintEntity);

		int pickLinkAtMouse(float* outDistance = nullptr, bool* outInsideSpan = nullptr);

		float worldPerPixel() const;

		float ballPickRadiusWorld() const;

		float linkPickRadiusWorld() const;

		static float distanceToSegment(vec2 p, vec2 a, vec2 b, bool& outInsideSpan);

		SimulationID getSimulationId(Entity e);

		void refreshSimulationIds();

		// -----------------------------------------------------------------------
		// Tag editor UI
		// -----------------------------------------------------------------------

		void setToolMode(ToolMode mode);

		void paintBallAtMouseNoUndo();

		vec2 computeBallCentroid() const;

		Entity addBuiltinShape(ShapeId shapeType, const vec2* spawnPos = nullptr);

		Entity addCustomShape(const std::string& path, const vec2* spawnPos = nullptr);

		void removeShapeEntity(Entity e);

		std::string formatBallLabel(Entity e) const;

		void handleBindingPickClick();

		void renderBindingOverlay(ImDrawList* drawList);

		void renderShapesTab();

		void renderSelectedShapeInspector();

		void loadCluster(const std::string& path, bool addToRecent = true, bool preserveSuppress = false);

		void onEntityShapeCollision(Registry& registry, ServiceProvider& services,
									WeirdEngine::EntityShapeCollisionEvent& event) override;
		int32_t nextShapeOrderForLayer(uint16_t layer) const;
	};
} // namespace WeirdEngine::Tools
