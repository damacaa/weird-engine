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

#include "shared/AsyncFileDialog.h"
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
		ClusterEditor() = default;

		~ClusterEditor() override = default;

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
			Paint = 4,
			AddShape = 5
		};

		enum class EditTarget : int
		{
			Dots = 0,
			Shapes = 1,
			Constraints = 2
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
		std::unordered_map<Entity, Entity> m_stableEntityIds;
		uint32_t m_nextStableEntityId = 1;
		Entity m_selectedShape = INVALID_ENTITY;
		Entity m_boundaryOutside = INVALID_ENTITY;
		Entity m_boundaryInside = INVALID_ENTITY;
		std::vector<Entity> m_selectedLinkConstraints;

		Shared::ShapeInspectorState m_shapeInspectorState;
		Shared::ShapeBindingPickRequest m_bindingPick;
		int m_newBuiltinShapeType = 0;
		char m_shapeNameBuf[64] = {};
		Entity m_shapeNameEntity = INVALID_ENTITY;
		char m_linkNameBuf[128] = {};
		Entity m_linkNameEntity = INVALID_ENTITY;
		Entity m_nameErrorEntity = INVALID_ENTITY;
		std::string m_nameErrorMsg;
		std::chrono::steady_clock::time_point m_lastShapePollTime = std::chrono::steady_clock::now();

		struct ClusterSnapshotState
		{
			std::vector<BallInfo> balls;
			std::vector<DistanceLink> links;
			std::vector<Entity> shapes;
			std::vector<Entity> selectedBalls;
			Entity selectedShape = INVALID_ENTITY;
			std::unordered_map<Entity, std::string> names;
			std::unordered_map<Entity, std::vector<std::string>> tags;
			std::unordered_map<Entity, Entity> stableEntityIds;
			uint32_t nextStableEntityId = 1;
		};

		struct ClusterUndoState
		{
			nlohmann::json sceneJson;
			std::vector<size_t> selectedBallIndices;
			int selectedShapeIndex = -1;
			std::vector<size_t> selectedLinkIndices;
		};

		struct LinkModifyState
		{
			bool pressPending = false;
			bool dragActive = false;
			Entity pressedLink = static_cast<Entity>(-1);
			Entity draggedConstraint = static_cast<Entity>(-1);
			float pressMouseX = 0.0f;
			float pressMouseY = 0.0f;
			float dragStartX = 0.0f;
			float dragStartDist = 0.0f;
			ClusterUndoState pendingUndo;
			bool hasPendingUndo = false;

			void reset()
			{
				pressPending = false;
				dragActive = false;
				pressedLink = static_cast<Entity>(-1);
				draggedConstraint = static_cast<Entity>(-1);
				hasPendingUndo = false;
			}
		};

		struct BallDragState
		{
			std::vector<DraggedBallEntry> balls;
			bool hasMoved = false;
			vec2 startMouseWorld{0.0f};
			vec2 primaryOffset{0.0f};
			bool resizedLinks = false;
			ClusterUndoState pendingUndo;
			bool hasPendingUndo = false;

			void reset()
			{
				balls.clear();
				hasMoved = false;
				resizedLinks = false;
				hasPendingUndo = false;
			}
		};

		struct ShapeDragState
		{
			Entity shape = INVALID_ENTITY;
			float startParams[8] = {};
			bool hasMoved = false;
			vec2 startMouseWorld{0.0f};
			bool boundHint = false;
			bool createdOnPress = false;
			ClusterUndoState pendingUndo;
			bool hasPendingUndo = false;

			void reset()
			{
				shape = INVALID_ENTITY;
				hasMoved = false;
				boundHint = false;
				createdOnPress = false;
				hasPendingUndo = false;
			}
		};

		struct BoxSelectState
		{
			vec2 startWorld{0.0f};
			vec2 currentWorld{0.0f};
			std::vector<Entity> baseBalls;

			void reset()
			{
				baseBalls.clear();
			}
		};

		struct PaintStrokeState
		{
			ClusterUndoState pendingUndo;
			bool changedAny = false;

			void reset()
			{
				changedAny = false;
			}
		};

		struct RightPanState
		{
			bool wasDown = false;
			bool didDrag = false;
			vec2 pressMousePx{0.0f};
			vec2 pressWorldPos{0.0f};
		};

		struct RelaxationState
		{
			bool active = false;
			bool stable = false;
			int stableFrames = 0;
			int stepCount = 0;
			float maxDrift = 0.0f;
			float repulsionStrength = 6.0f;
			float speed = 1.0f;
			std::unordered_map<Entity, vec2> velocities;

			void stop()
			{
				active = false;
				velocities.clear();
			}
		};

		struct RotateState
		{
			bool dragging = false;
			bool hasUndo = false;
			ClusterUndoState undoState;
			float dragAngleDeg = 0.0f;
			vec2 startCenter{0.0f};
			std::vector<vec2> startPositions;

			void reset()
			{
				dragging = false;
				hasUndo = false;
				dragAngleDeg = 0.0f;
				startPositions.clear();
			}
		};

		enum class FileDialogTag
		{
			OpenCluster,
			SaveCluster,
			OpenCustomShape
		};

		std::vector<Entity> m_selectedBalls;
		Entity m_constraintStartBall = static_cast<Entity>(-1);
		bool m_constraintDragActive = false;
		bool m_constraintDragChained = false;
		Entity m_uiHoveredLink = static_cast<Entity>(-1);
		Entity m_uiHoveredShape = INVALID_ENTITY;
		LinkModifyState m_linkModify;
		BallDragState m_ballDrag;
		ShapeDragState m_shapeDrag;
		BoxSelectState m_boxSelect;
		PaintStrokeState m_paint;
		RightPanState m_rightPan;
		std::vector<Shared::CustomShapeMenuEntry> m_cachedCustomShapeEntries;
		bool m_hasPendingCustomShapePos = false;
		vec2 m_pendingCustomShapePos{0.0f};
		bool m_pickCustomShapeForAddTool = false;
		bool m_openNewShapeModal = false;
		bool m_newShapeForAddTool = false;
		char m_newShapeNameBuf[128] = "NewShape";
		bool m_addShapeIsCustom = false;
		ShapeId m_selectedAddShapeId = DefaultShapes::Circle;
		std::string m_selectedAddCustomShapePath;
		bool m_middleWasDown = false;
		bool m_gravityEnabled = true;
		bool m_isSimulating = false;
		float m_playGravity = -10.0f;
		float m_playDamping = 0.01f;

		UndoHistory<ClusterUndoState> m_undoHistory;
		ClusterUndoState m_uiDragUndoState;
		bool m_hasUiDragUndo = false;

		ClusterSnapshotState m_playSnapshot;
		bool m_hasPlaySnapshot = false;
		ClusterSnapshotState m_manualSnapshot;
		bool m_hasManualSnapshot = false;
		GridMode m_grid = GridMode::Off;
		bool m_showGizmos = true;
		LeftAction m_leftAction = LeftAction::None;
		int m_selectedMaterial = 1;

		ToolMode m_toolMode = ToolMode::Select;
		EditTarget m_editTarget = EditTarget::Dots;
		std::array<ToolMode, 3> m_lastToolPerTarget = {ToolMode::Select, ToolMode::Select, ToolMode::Select};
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

		// Scene file state
		std::string m_currentFilePath;
		bool m_suppressRecentForCurrentFile = false;
		Shared::AsyncFileDialogQueue<FileDialogTag> m_fileDialogs;
		bool m_pendingNewCluster = false;
		UnsavedChangesPrompt m_unsavedPrompt;

		// Relaxation state
		RelaxationState m_relax;

		// Cluster rotation UI state
		RotateState m_rotate;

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
		static constexpr float LEFT_BAR_WIDTH = 112.0f;
		static constexpr float BOTTOM_BAR_HEIGHT = 38.0f;

		float viewportLeft() const
		{
			return LEFT_BAR_WIDTH;
		}

		float viewportRight() const
		{
			const int winW = Display::width > 0 ? Display::width : 1280;
			return (std::max)(viewportLeft() + 1.0f, static_cast<float>(winW) - PANEL_WIDTH);
		}

		float viewportWidth() const
		{
			return (std::max)(1.0f, viewportRight() - viewportLeft());
		}

		float viewportTop() const
		{
			return m_menuBarHeight;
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

		void renderAddShapeWindow();

		void renderNewShapeModal();

		std::string selectedAddShapeLabel() const;

		void refreshCustomShapeEntries();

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

		void drawShapeOutlineOverlay(ImDrawList* drawList, const Transform& cam, Entity e, ImU32 color, float thickness,
									 bool dashed = false) const;

		void renderSelectionOverlay(ImDrawList* drawList);

		void renderBallDragOverlay(ImDrawList* drawList) const;

		void renderRotatePivotOverlay(ImDrawList* drawList) const;

		void renderGridOverlay(ImDrawList* drawList);

		ImVec2 worldToImGuiScreen(const Transform& cam, vec2 world) const;

		ImU32 materialToImColor(uint16_t materialId, uint8_t alpha = 255) const;

		static void drawTextPill(ImDrawList* drawList, ImVec2 pos, ImU32 bgCol, ImU32 borderCol, ImU32 textCol,
								 const char* text);

		void renderFixedPinsOverlay(ImDrawList* drawList);
		void renderHiddenDotsOverlay(ImDrawList* drawList) const;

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

		Entity assignStableEntityId(Entity e);
		void releaseStableEntityId(Entity e);
		void syncStableEntityIdsFromLoaded(const std::unordered_map<Entity, Entity>& loadedSourceIds,
										   bool resetCounter);
		void ensureAllStableEntityIds();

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

		std::string importCustomShapeToAssets(const std::string& sourcePath);

		std::string createNewShapeAsset(std::string name);

		void requestNewCustomShape(bool forAddTool);

		void pollFileActions();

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
		void handlePaintToolInput(bool freshClick, bool leftHeld);
		void handleAddShapePress(vec2 mouseWorld);
		void handleSelectModePress(vec2 mouseWorld);
		void handleBallDragInput(bool leftHeld, vec2 mouseWorld);
		void handleLinkDragInput(bool leftHeld);
		void handleShapeDragInput(bool leftHeld, vec2 mouseWorld);
		void handleBoxSelectInput(bool leftHeld, vec2 mouseWorld);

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
		void setEditTarget(EditTarget target, bool restoreTool = true);
		void cycleEditTarget(int step = 1);
		static bool isToolAllowedForTarget(ToolMode mode, EditTarget target);
		static EditTarget defaultTargetForTool(ToolMode mode);
		static const char* editTargetName(EditTarget target);

		void paintBallAtMouseNoUndo();

		vec2 computeBallCentroid() const;

		Entity addBuiltinShape(ShapeId shapeType, const vec2* spawnPos = nullptr, bool recordUndo = true);

		Entity addCustomShape(const std::string& path, const vec2* spawnPos = nullptr, bool recordUndo = true);

		void removeShapeEntity(Entity e);
		void setBallDotRenderer(Entity e, bool enabled, bool recordUndo = true);
		void setSelectedBallsDotRenderer(bool enabled);
		void setAllBallsDotRenderer(bool enabled);

		std::string formatBallLabel(Entity e) const;
		std::string formatShapeLabel(Entity e) const;
		std::string describeEntityForNameError(Entity e) const;
		bool trySetUniqueEntityName(Entity entity, const std::string& newName);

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
