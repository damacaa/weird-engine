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
		ClusterEditor()
		{
			std::lock_guard<std::mutex> lock(s_liveClusterMutex);
			s_liveClusterEditors.insert(this);
		}

		~ClusterEditor() override
		{
			std::lock_guard<std::mutex> lock(s_liveClusterMutex);
			s_liveClusterEditors.erase(this);
		}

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

		void onStart(Registry& registry, ServiceProvider& services) override
		{
			m_tempRegistry = &registry;
			m_tempSvc = &services;

			services.render().setWorldSmoothFactor(0.05f);

			m_distTextActive = false;
			m_stiffTextActive = false;
			m_cameraPosition = vec3(0.0f, 0.0f, 35.0f);
			m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity()).position = m_cameraPosition;

			services.render().getBackground().type = BackgroundType::Grid;
			services.render().getBackground().scale = 1.0f;
			services.render().getBackground().parallax = 1.0f;

			// Request neutral simulation behavior for this editor scene.
			services.physics().setGravity(0.0f);
			services.physics().setDamping(1.0f);

			for (size_t i = 0; i < ColorPalette::Default.size() && i < 16; ++i)
			{
				auto& m = m_tempSvc->materials2D().get(static_cast<uint16_t>(i));
				m.color = ColorPalette::Default[i];
			}

			{
				m_boundaryOutside = m_tempSvc->shapes().addShape({.shapeId = DefaultShapes::Circle,
																  .variables = {0.0f, 0.0f, 3000.0f},
																  .material = 0,
																  .combination = CombinationType::Addition,
																  .layer = BOUNDARY_LAYER});

				m_boundaryInside = m_tempSvc->shapes().addShape({.shapeId = DefaultShapes::Box,
																 .variables = {0.0f, 0.0f, 20.0f, 20.0f},
																 .material = 0,
																 .combination = CombinationType::Subtraction,
																 .layer = BOUNDARY_LAYER});

				m_tempSvc->serialization().blacklistEntity(m_boundaryOutside);
				m_tempSvc->serialization().blacklistEntity(m_boundaryInside);
			}

			syncResourceBasePath();

			ToolLaunchRequest req = ToolsSession::getInstance().consumeClusterLaunchRequest();
			switch (req.mode)
			{
				case ToolLaunchRequest::Mode::OpenFile:
					if (!req.path.empty() && std::filesystem::exists(req.path))
					{
						loadCluster(req.path, req.addToRecent);
					}
					break;
				case ToolLaunchRequest::Mode::NewEmpty:
					m_currentFilePath.clear();
					m_suppressRecentForCurrentFile = false;
					std::snprintf(m_fileNameBuf, sizeof(m_fileNameBuf), "%s", "cluster");
					ToolsSession::getInstance().clusterState() = ClusterEditorSession{};
					break;
				case ToolLaunchRequest::Mode::OpenProject:
				case ToolLaunchRequest::Mode::ResumeOrDefault:
				default:
				{
					const auto& saved = ToolsSession::getInstance().clusterState();
					if (saved.hasState)
					{
						if (saved.toolMode >= 0 && saved.toolMode <= static_cast<int>(ToolMode::Paint))
						{
							m_toolMode = static_cast<ToolMode>(saved.toolMode);
						}
						else
						{
							m_toolMode = ToolMode::Select;
						}
						m_grid = static_cast<GridMode>(saved.gridMode);
						m_selectedMaterial = saved.selectedMaterial;
						m_gravityEnabled = saved.gravityEnabled;
						m_playGravity = saved.playGravity;
						m_playDamping = saved.playDamping;

						if (saved.hasEntities && !saved.tempSessionFilePath.empty() &&
							std::filesystem::exists(saved.tempSessionFilePath))
						{
							loadCluster(saved.tempSessionFilePath, false, true);
						}

						if (saved.isDirty)
						{
							m_undoHistory.setDirtyState(true);
						}
						else
						{
							markClusterClean();
						}

						m_currentFilePath = saved.currentFilePath;
						m_suppressRecentForCurrentFile = saved.suppressRecentForCurrentFile;
						std::snprintf(m_fileNameBuf, sizeof(m_fileNameBuf), "%s", saved.fileNameBuf.c_str());

						m_cameraPosition = saved.cameraPosition;
						auto& camTransform =
							m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
						camTransform.position = m_cameraPosition;
						m_tempRegistry->setComponentDirty(camTransform);
						m_cameraCentered = true;
					}
					break;
				}
			}
		}

		void onDestroy(Registry& registry, ServiceProvider& services) override
		{
			m_tempRegistry = &registry;
			m_tempSvc = &services;

			if (m_isSimulating)
			{
				setSimulation(false);
			}

			auto& state = ToolsSession::getInstance().clusterState();
			state.hasState = true;
			state.hasEntities = !m_balls.empty() || !m_shapes.empty();
			state.currentFilePath = m_currentFilePath;
			state.suppressRecentForCurrentFile = m_suppressRecentForCurrentFile;
			state.isDirty = isClusterDirty();
			state.fileNameBuf = m_fileNameBuf;
			state.cameraPosition =
				m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity()).position;
			state.toolMode = static_cast<int>(m_toolMode);
			state.gridMode = static_cast<int>(m_grid);
			state.selectedMaterial = m_selectedMaterial;
			state.gravityEnabled = m_gravityEnabled;
			state.playGravity = m_playGravity;
			state.playDamping = m_playDamping;

			if (state.hasEntities)
			{
				state.tempSessionFilePath = ToolsSession::getClusterTempSessionPath();
				services.serialization().saveScene(state.tempSessionFilePath);
			}
			else
			{
				state.tempSessionFilePath.clear();
			}
		}

		void onUpdate(Registry& registry, ServiceProvider& services) override
		{
			m_tempRegistry = &registry;
			m_tempSvc = &services;
			m_cameraPosition = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity()).position;

			pollFileActions();
			ToolsSession::getInstance().projectRunner().update();

			{
				auto now = std::chrono::steady_clock::now();
				if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastShapePollTime).count() >= 250)
				{
					m_lastShapePollTime = now;
					if (m_tempSvc->shapes().pollCustomShapesChanged())
					{
						m_tempSvc->render().forceShaderRefresh2D();
					}
				}
			}

			const bool modalBlocking =
				m_unsavedPrompt.isOpenOrPending() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
			if (modalBlocking)
			{
				return;
			}

			const bool wantText = ImGui::GetIO().WantTextInput;
			const bool ctrlHeld = isCtrlHeld();

			if ((!wantText && !ctrlHeld && m_tempSvc->input().getKeyDown(Input::Q)) ||
				m_tempSvc->input().getGamepadButtonDown(Input::GamepadButton::North))
			{
				confirmLeaveCluster([this]()
									{ ToolsSession::getInstance().navigateBack(*m_tempSvc, SCENE_CLUSTER_EDITOR); });
				return;
			}

			if (!wantText && m_tempSvc->input().getKeyDown(Input::Space))
			{
				toggleSimulation();
			}

			if (!wantText && !ImGui::IsAnyItemActive() && !ctrlHeld)
			{
				const Input::KeyCode toolKeys[5] = {Input::Num1, Input::Num2, Input::Num3, Input::Num4, Input::Num5};
				const ToolMode keyModes[5] = {ToolMode::Select, ToolMode::Add, ToolMode::Spring, ToolMode::Distance,
											  ToolMode::Paint};
				for (int i = 0; i < 5; ++i)
				{
					if (m_tempSvc->input().getKeyDown(toolKeys[i]))
					{
						setToolMode(keyModes[i]);
					}
				}

				if (m_tempSvc->input().getKeyDown(Input::Esc))
				{
					if (m_bindingPick.active)
					{
						m_bindingPick = {};
					}
					else if (isValidEntityId(m_constraintStartBall))
					{
						m_constraintStartBall = static_cast<Entity>(-1);
					}
					else if (m_leftAction == LeftAction::BoxSelect)
					{
						m_selectedBalls = m_boxSelectBaseBalls;
						m_boxSelectBaseBalls.clear();
						m_leftAction = LeftAction::None;
					}
					else if (hasAnySelection())
					{
						clearAllSelection();
					}
					else if (m_toolMode != ToolMode::Select)
					{
						setToolMode(ToolMode::Select);
					}
				}

				if (m_tempSvc->input().getKeyDown(Input::P))
				{
					togglePinSelectedOrHovered();
				}

				if (m_tempSvc->input().getKeyDown(Input::F))
				{
					frameCluster();
				}

				if (m_tempSvc->input().getKeyDown(Input::G))
				{
					const int next = (static_cast<int>(m_grid) + 1) % 3;
					m_grid = static_cast<GridMode>(next);
				}

				if (m_leftAction == LeftAction::None && !m_isRotatingDrag && m_tempSvc->input().getKeyDown(Input::X))
				{
					handleDeleteKey();
				}
			}

			if (!wantText && !ImGui::IsAnyItemActive() && m_leftAction == LeftAction::None && !m_isRotatingDrag &&
				(m_tempSvc->input().getKeyDown(Input::Delete) || m_tempSvc->input().getKeyDown(Input::Backspace)))
			{
				handleDeleteKey();
			}

			if (m_pendingNewCluster)
			{
				m_pendingNewCluster = false;
				requestNewCluster();
			}

			handleCameraInput();
			handleRightMouseInput();
			handleLeftMouseInput();
			if (m_isRelaxing)
			{
				stepRelaxation(m_tempSvc->time().deltaTime());
			}
			pruneSelections();
			removeFallenBalls();
		}

		void handleImGuiShortcuts()
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}

			const bool modalBlocking =
				m_unsavedPrompt.isOpenOrPending() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
			if (modalBlocking)
			{
				return;
			}

			const bool allowUndo = !m_isSimulating && !m_isRotatingDrag && m_leftAction == LeftAction::None;
			switch (pollUndoShortcut(allowUndo))
			{
				case UndoShortcutAction::Undo:
					undo();
					return;
				case UndoShortcutAction::Redo:
					redo();
					return;
				case UndoShortcutAction::None:
					break;
			}

			const ImGuiIO& io = ImGui::GetIO();
			if (!io.KeyCtrl || io.KeyAlt || io.WantTextInput)
			{
				return;
			}

			if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false))
			{
				saveCluster();
			}
			else if (!io.KeyShift && (ImGui::IsKeyPressed(ImGuiKey_O, false) || ImGui::IsKeyPressed(ImGuiKey_L, false)))
			{
				requestOpenLoadFileDialog();
			}
			else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_N, false))
			{
				requestNewCluster();
			}
			else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_A, false) && !ImGui::IsAnyItemActive())
			{
				selectAllBalls();
				requestSideTab(SideTab::Inspector);
			}
		}

		void onCustomUI(Registry& registry, ServiceProvider& services) override
		{
			m_tempRegistry = &registry;
			m_tempSvc = &services;

			renderMenuBar();
			handleImGuiShortcuts();
			renderModeToolbar();
			renderBottomBar();
			renderSidePanel();
			renderViewportContextMenu();
			renderControlsWindow();
			renderSceneOverlay();
			renderUnsavedChangesModal();
			ToolsSession::updateProjectRunnerUI(!m_unsavedPrompt.isOpenOrPending(),
												[this](std::function<void()> proceed)
												{ saveBeforeProceed(std::move(proceed)); });

			if (!m_cameraCentered && m_menuBarHeight > 0.0f)
			{
				m_cameraCentered = true;
				if (!m_balls.empty())
				{
					frameCluster();
				}
				else
				{
					centerCameraOnSceneView();
				}
			}
		}

		// -----------------------------------------------------------------------
		// ImGui editor UI
		// -----------------------------------------------------------------------

		void renderMenuBar()
		{
			const auto confirmLeave = [this](std::function<void()> proceed)
			{ confirmLeaveCluster(std::move(proceed)); };

			ImGui::PushStyleColor(ImGuiCol_MenuBarBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));
			if (ImGui::BeginMainMenuBar())
			{
				m_menuBarHeight = ImGui::GetWindowSize().y;

				if (ImGui::BeginMenu("File"))
				{
					if (ImGui::MenuItem("New Cluster", "Ctrl+N"))
					{
						m_pendingNewCluster = true;
					}
					if (ImGui::MenuItem("Open Cluster...", "Ctrl+O"))
					{
						requestOpenLoadFileDialog();
					}

					auto recentClusters = ToolsSession::getInstance().getRecentPathsByType(RecentItemType::Cluster);
					if (ImGui::BeginMenu("Recent Clusters", !recentClusters.empty()))
					{
						for (const auto& path : recentClusters)
						{
							std::string filename = std::filesystem::path(path).filename().string();
							if (ImGui::MenuItem(filename.c_str()))
							{
								requestLoadCluster(path, true);
							}
							if (ImGui::IsItemHovered() && ImGui::BeginTooltip())
							{
								ImGui::TextUnformatted(path.c_str());
								ImGui::EndTooltip();
							}
						}
						ImGui::EndMenu();
					}

					const bool hasFile = !m_currentFilePath.empty();
					if (ImGui::MenuItem(hasFile ? "Save Cluster" : "Save Cluster...", "Ctrl+S"))
					{
						saveCluster();
					}
					if (ImGui::MenuItem("Save Cluster As..."))
					{
						openSaveFileDialog();
					}

					ImGui::Separator();
					ToolsSession::renderFileNavigationMenuItems(*m_tempSvc, SCENE_CLUSTER_EDITOR, confirmLeave);
					ImGui::EndMenu();
				}

				if (ImGui::BeginMenu("Edit"))
				{
					if (ImGui::MenuItem("Undo", "Ctrl+Z", false, canUndo()))
					{
						undo();
					}
					if (ImGui::MenuItem("Redo", "Ctrl+Shift+Z / Ctrl+Y", false, canRedo()))
					{
						redo();
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Select All Dots", "Ctrl+A", false, !m_balls.empty()))
					{
						selectAllBalls();
						requestSideTab(SideTab::Inspector);
					}
					if (ImGui::MenuItem("Deselect", "Esc", false, hasAnySelection()))
					{
						clearAllSelection();
					}
					if (ImGui::MenuItem("Delete Selected", "Del / X", false, hasAnySelection()))
					{
						handleDeleteKey();
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Toggle Pin Selected", "P", false, !m_selectedBalls.empty()))
					{
						togglePinSelectedOrHovered();
					}
					ImGui::EndMenu();
				}

				if (ImGui::BeginMenu("View"))
				{
					if (ImGui::MenuItem("Frame Cluster", "F"))
					{
						frameCluster();
					}
					if (ImGui::MenuItem("Reset Camera"))
					{
						auto& camTransform =
							m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
						camTransform.position.z = 35.0f;
						m_tempRegistry->setComponentDirty(camTransform);
						centerCameraOnSceneView();
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Grid: Off", nullptr, m_grid == GridMode::Off))
					{
						m_grid = GridMode::Off;
					}
					if (ImGui::MenuItem("Grid: Square", nullptr, m_grid == GridMode::Square))
					{
						m_grid = GridMode::Square;
					}
					if (ImGui::MenuItem("Grid: Hex", nullptr, m_grid == GridMode::Hex))
					{
						m_grid = GridMode::Hex;
					}
					ImGui::EndMenu();
				}

				if (ImGui::BeginMenu("Simulation"))
				{
					if (ImGui::MenuItem(m_isSimulating ? "Stop Simulation" : "Play Simulation", "Space"))
					{
						toggleSimulation();
					}
					ImGui::Separator();
					if (ImGui::DragFloat("Play Gravity", &m_playGravity, 0.1f, -50.0f, 50.0f, "%.1f") && m_isSimulating)
					{
						m_tempSvc->physics().setGravity(m_gravityEnabled ? m_playGravity : 0.0f);
					}
					if (ImGui::DragFloat("Play Damping", &m_playDamping, 0.001f, 0.0f, 1.0f, "%.3f") && m_isSimulating)
					{
						m_tempSvc->physics().setDamping(m_playDamping);
					}
					if (ImGui::MenuItem("Take Snapshot"))
					{
						takeManualSnapshot();
					}
					if (ImGui::MenuItem("Restore Snapshot", nullptr, false, m_hasManualSnapshot))
					{
						restoreManualSnapshot();
					}
					ImGui::EndMenu();
				}

				if (ImGui::BeginMenu("Tools"))
				{
					ToolsSession::renderToolsMenuItems(*m_tempSvc, SCENE_CLUSTER_EDITOR, confirmLeave);
					ImGui::EndMenu();
				}

				if (ImGui::BeginMenu("Help"))
				{
					ImGui::MenuItem("Controls", nullptr, &m_showControls);
					ImGui::EndMenu();
				}

				ToolsSession::renderQuickBackMenuButton(*m_tempSvc, SCENE_CLUSTER_EDITOR, confirmLeave);
				ToolsSession::renderProjectRunMenuButton([this](std::function<void()> proceed)
														 { saveBeforeProceed(std::move(proceed)); });

				std::string statusText = m_currentFilePath.empty()
											 ? ("Unsaved (" + currentFileName() + ")")
											 : std::filesystem::path(m_currentFilePath).filename().string();
				if (isClusterDirty())
				{
					statusText += "*";
				}
				float textWidth = ImGui::CalcTextSize(statusText.c_str()).x;
				float rightX = (std::max)(ImGui::GetCursorPosX() + 12.0f, ImGui::GetWindowWidth() - textWidth - 20.0f);
				ImGui::SameLine(rightX);
				ImGui::TextDisabled("%s", statusText.c_str());

				ImGui::EndMainMenuBar();
			}
			ImGui::PopStyleColor();
		}

		void renderModeToolbar()
		{
			const float viewW = viewportWidth();
			ImGui::SetNextWindowPos(ImVec2(0.0f, m_menuBarHeight), ImGuiCond_Always);
			ImGui::SetNextWindowSize(ImVec2(viewW, TOP_BAR_HEIGHT), ImGuiCond_Always);

			const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
										   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
										   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
										   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavFocus;

			ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
			ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.14f, 0.14f, 0.155f, 1.0f));

			if (ImGui::Begin("##ClusterModeToolbar", nullptr, flags))
			{
				struct ToolDef
				{
					const char* label;
					ToolMode mode;
					ImVec4 activeColor;
					const char* tooltip;
				};
				static constexpr ToolDef tools[5] = {
					{"Select [1]", ToolMode::Select, ImVec4(0.18f, 0.52f, 0.72f, 1.0f),
					 "Select & move dots, links, or shapes. Drag empty space to box-select. Shift+click for "
					 "multi-select."},
					{"Add Dot [2]", ToolMode::Add, ImVec4(0.20f, 0.58f, 0.36f, 1.0f),
					 "Click to spawn a dot with the active material."},
					{"Spring [3]", ToolMode::Spring, ImVec4(0.72f, 0.45f, 0.14f, 1.0f),
					 "Click A then B (or drag A -> B) to create a spring link."},
					{"Distance [4]", ToolMode::Distance, ImVec4(0.16f, 0.50f, 0.68f, 1.0f),
					 "Click A then B (or drag A -> B) to create a rigid distance constraint."},
					{"Paint [5]", ToolMode::Paint, ImVec4(0.56f, 0.30f, 0.68f, 1.0f),
					 "Click or drag across dots to paint them with the active material."},
				};

				for (int i = 0; i < 5; ++i)
				{
					if (i > 0)
					{
						ImGui::SameLine();
					}
					const bool selected = (m_toolMode == tools[i].mode);
					if (selected)
					{
						ImGui::PushStyleColor(ImGuiCol_Button, tools[i].activeColor);
						ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tools[i].activeColor);
					}
					if (ImGui::Button(tools[i].label, ImVec2(0.0f, 26.0f)))
					{
						setToolMode(tools[i].mode);
					}
					if (selected)
					{
						ImGui::PopStyleColor(2);
					}
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("%s", tools[i].tooltip);
					}
				}

				ImGui::SameLine(0.0f, 16.0f);
				const vec4 activeCol =
					m_tempSvc->materials2D().get(static_cast<uint16_t>((std::clamp)(m_selectedMaterial, 0, 15))).color;
				if (ImGui::ColorButton("##ToolbarMatBtn", ImVec4(activeCol.x, activeCol.y, activeCol.z, 1.0f),
									   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
									   ImVec2(26.0f, 26.0f)))
				{
					ImGui::OpenPopup("##ToolbarMaterialPopup");
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Active Material %d (click to pick)", m_selectedMaterial);
				}
				if (ImGui::BeginPopup("##ToolbarMaterialPopup"))
				{
					ImGui::TextDisabled("Active Material (%d)", m_selectedMaterial);
					ImGui::Separator();
					const float sw = 26.0f;
					for (int i = 0; i < 16; ++i)
					{
						if (i % 4 != 0)
						{
							ImGui::SameLine();
						}
						ImGui::PushID(i);
						const bool sel = (m_selectedMaterial == i);
						const vec4 c = m_tempSvc->materials2D().get(static_cast<uint16_t>(i)).color;
						if (sel)
						{
							ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.5f);
							ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
						}
						if (ImGui::ColorButton("##sw", ImVec4(c.x, c.y, c.z, 1.0f),
											   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
											   ImVec2(sw, sw)))
						{
							m_selectedMaterial = i;
							ImGui::CloseCurrentPopup();
						}
						if (sel)
						{
							ImGui::PopStyleColor();
							ImGui::PopStyleVar();
						}
						if (ImGui::IsItemHovered())
						{
							ImGui::SetTooltip("Material %d", i);
						}
						ImGui::PopID();
					}
					ImGui::EndPopup();
				}

				const float gridControlW = 122.0f;
				const float rightX = (std::max)(ImGui::GetCursorPosX() + 12.0f, viewW - gridControlW - 10.0f);
				ImGui::SameLine(rightX);
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled("Grid");
				ImGui::SameLine(0.0f, 6.0f);
				ImGui::SetNextItemWidth(82.0f);
				const char* gridItems[] = {"Off", "Square", "Hex"};
				int gridIndex = static_cast<int>(m_grid);
				if (ImGui::Combo("##ToolbarGrid", &gridIndex, gridItems, IM_ARRAYSIZE(gridItems)))
				{
					m_grid = static_cast<GridMode>(gridIndex);
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Cycle Grid Snap [G]");
				}
			}
			ImGui::End();

			ImGui::PopStyleColor();
			ImGui::PopStyleVar(3);
		}

		void renderBottomBar()
		{
			const float viewW = viewportWidth();
			ImGui::SetNextWindowPos(ImVec2(0.0f, viewportBottom()), ImGuiCond_Always);
			ImGui::SetNextWindowSize(ImVec2(viewW, BOTTOM_BAR_HEIGHT), ImGuiCond_Always);

			const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
										   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
										   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
										   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavFocus;

			ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
			ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.14f, 0.14f, 0.15f, 1.0f));

			if (ImGui::Begin("##ClusterBottomBar", nullptr, flags))
			{
				char hintBuf[192]{};
				if (m_bindingPick.active)
				{
					const bool pickingB =
						(m_bindingPick.slotIndex == -1 && m_bindingPick.presetEntityA != INVALID_ENTITY) ||
						(m_bindingPick.slotIndex >= 0 && m_bindingPick.targetSlotAB == 1);
					std::snprintf(hintBuf, sizeof(hintBuf),
								  pickingB ? "Binding pick: click Dot B (Esc / RMB cancels)"
										   : "Binding pick: click Dot A (Esc / RMB cancels)");
				}
				else if (isValidEntityId(m_constraintStartBall))
				{
					std::snprintf(hintBuf, sizeof(hintBuf), "Click or release on target dot (Esc / RMB cancels)");
				}
				else if (m_toolMode == ToolMode::Select)
				{
					if (!m_selectedBalls.empty())
					{
						std::snprintf(hintBuf, sizeof(hintBuf),
									  "%zu dot(s) selected  |  Drag move  |  Del/X delete  |  P pin  |  RMB/MMB pan",
									  m_selectedBalls.size());
					}
					else if (!m_selectedLinkConstraints.empty())
					{
						std::snprintf(hintBuf, sizeof(hintBuf),
									  "%zu link(s) selected  |  Drag sideways dist  |  Del/X delete  |  RMB/MMB pan",
									  m_selectedLinkConstraints.size());
					}
					else if (isValidEntityId(m_selectedShape))
					{
						std::snprintf(hintBuf, sizeof(hintBuf),
									  "1 shape selected  |  Drag move (unbound)  |  Del/X delete  |  RMB/MMB pan");
					}
					else
					{
						std::snprintf(hintBuf, sizeof(hintBuf),
									  "LMB select/drag/box  |  RMB click menu  |  RMB/MMB drag pan  |  Wheel zoom");
					}
				}
				else if (m_toolMode == ToolMode::Add)
				{
					std::snprintf(hintBuf, sizeof(hintBuf), "LMB spawn dot (mat %d)  |  RMB/MMB pan  |  Wheel zoom",
								  m_selectedMaterial);
				}
				else if (m_toolMode == ToolMode::Spring || m_toolMode == ToolMode::Distance)
				{
					std::snprintf(hintBuf, sizeof(hintBuf),
								  "LMB click or drag dot A -> B  |  Esc/RMB cancel  |  RMB/MMB pan");
				}
				else if (m_toolMode == ToolMode::Paint)
				{
					std::snprintf(hintBuf, sizeof(hintBuf), "LMB click or drag to paint dots (mat %d)  |  RMB/MMB pan",
								  m_selectedMaterial);
				}

				const float rightGroupW = 210.0f;
				const float maxHintW = (std::max)(80.0f, viewW - rightGroupW - 24.0f);
				ImGui::AlignTextToFramePadding();
				if (m_bindingPick.active || isValidEntityId(m_constraintStartBall))
				{
					ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "%s", hintBuf);
				}
				else
				{
					ImGui::PushTextWrapPos(maxHintW);
					ImGui::TextDisabled("%s", hintBuf);
					ImGui::PopTextWrapPos();
				}

				ImGui::SameLine((std::max)(ImGui::GetCursorPosX() + 12.0f, viewW - rightGroupW - 10.0f));
				if (ImGui::Checkbox("Gravity", &m_gravityEnabled) && m_isSimulating && m_tempSvc != nullptr)
				{
					m_tempSvc->physics().setGravity(m_gravityEnabled ? m_playGravity : 0.0f);
				}
				ImGui::SameLine(0.0f, 12.0f);
				if (m_isSimulating)
				{
					ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.3f, 0.2f, 1.0f));
					if (ImGui::Button("Pause (Space)", ImVec2(120.0f, 26.0f)))
					{
						toggleSimulation();
					}
					ImGui::PopStyleColor();
				}
				else
				{
					ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.6f, 0.3f, 1.0f));
					if (ImGui::Button("Play (Space)", ImVec2(120.0f, 26.0f)))
					{
						toggleSimulation();
					}
					ImGui::PopStyleColor();
				}
			}
			ImGui::End();

			ImGui::PopStyleColor();
			ImGui::PopStyleVar(3);
		}

		void renderClustersSection()
		{
			if (!ImGui::CollapsingHeader("Layout & Relaxation", ImGuiTreeNodeFlags_DefaultOpen))
			{
				return;
			}

			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float buttonWidth = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;

			if (m_isRelaxing)
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.25f, 0.25f, 1.0f));
				if (ImGui::Button("Stop Relaxing", ImVec2(buttonWidth, 26.0f)))
				{
					m_isRelaxing = false;
					m_relaxationVelocities.clear();
				}
				ImGui::PopStyleColor();
			}
			else
			{
				if (ImGui::Button("Center & Relax", ImVec2(buttonWidth, 26.0f)))
				{
					startRelaxation();
				}
			}

			ImGui::SameLine();

			const bool gridOn = gridEnabled();
			if (!gridOn)
			{
				ImGui::BeginDisabled();
			}
			const bool fitToGrid = ImGui::Button("Fit to Grid", ImVec2(buttonWidth, 26.0f));
			if (!gridOn)
			{
				ImGui::EndDisabled();
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("Enable Grid Snap in the top toolbar (or press G) first.");
				}
			}

			if (fitToGrid)
			{
				fitClustersToGrid();
			}

			const ConflictStats stats =
				(!m_links.empty() || m_balls.size() >= 2) ? computeConstraintConflictStats() : ConflictStats{};
			const bool disableRelax = (m_links.empty() && stats.overlappingPairs == 0);
			if (disableRelax)
			{
				ImGui::BeginDisabled();
			}
			if (ImGui::Button("Relax Distances", ImVec2(buttonWidth, 26.0f)))
			{
				relaxConstraintDistances();
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip("Separate overlapping bodies (< %.1f), settle constraints to a feasible equilibrium "
								  "(>= %.1f), and update all rest distances.",
								  BALL_DIAMETER, BALL_DIAMETER);
			}
			if (disableRelax)
			{
				ImGui::EndDisabled();
			}
			ImGui::SameLine();
			const bool noLinks = m_links.empty();
			if (noLinks)
			{
				ImGui::BeginDisabled();
			}
			if (ImGui::Button("Match Cur Dist", ImVec2(buttonWidth, 26.0f)))
			{
				applyAllCurrentDistances(true);
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip(
					"Set every constraint's rest distance to its current endpoint distance without moving "
					"balls.");
			}
			if (noLinks)
			{
				ImGui::EndDisabled();
			}

			const bool canMinimize = (m_balls.size() >= 2);
			if (!canMinimize)
			{
				ImGui::BeginDisabled();
			}
			if (ImGui::Button("Minimize Dist", ImVec2(buttonWidth, 24.0f)))
			{
				minimizeConstraintDistances();
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip("Pull free balls inward cleanly without overlapping (< %.1f) and update all "
								  "constraint distances.",
								  BALL_DIAMETER);
			}
			if (!canMinimize)
			{
				ImGui::EndDisabled();
			}
			ImGui::SameLine();
			if (ImGui::Button("Center Only", ImVec2(buttonWidth, 24.0f)))
			{
				centerClusters(true);
			}

			ImGui::Spacing();
			ImGui::Text("Rotate Around Center");
			const bool canRotate = (m_balls.size() >= 2);
			if (!canRotate)
			{
				ImGui::BeginDisabled();
			}
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::SliderFloat("##rotateDeg", &m_rotateDragAngleDeg, -180.0f, 180.0f, "%.1f deg"))
			{
				if (!m_isRotatingDrag)
				{
					if (collectBallPositionsAndCentroid(m_rotateStartPositions, m_rotateStartCenter))
					{
						m_rotateUndoState = captureUndoState();
						m_hasRotateUndo = true;
						m_isRotatingDrag = true;
						m_isRelaxing = false;
						m_relaxationVelocities.clear();
					}
				}
				if (m_isRotatingDrag)
				{
					applyRotationFromPositions(m_rotateStartPositions, m_rotateStartCenter, m_rotateDragAngleDeg);
				}
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip("Drag to rotate all entities around their center (Ctrl+Click to type angle)");
			}
			if (m_isRotatingDrag && (ImGui::IsItemDeactivatedAfterEdit() || !ImGui::IsItemActive()))
			{
				if (m_hasRotateUndo && std::abs(m_rotateDragAngleDeg) > 1e-4f)
				{
					commitUndoState(m_rotateUndoState);
				}
				resetRotateDragState();
			}

			const float rotBtnW = (ImGui::GetContentRegionAvail().x - spacing * 3.0f) * 0.25f;
			const float stepAngles[4] = {-90.0f, -15.0f, 15.0f, 90.0f};
			const char* stepLabels[4] = {"-90", "-15", "+15", "+90"};
			const char* stepTips[4] = {"Rotate 90 deg CW", "Rotate 15 deg CW", "Rotate 15 deg CCW",
									   "Rotate 90 deg CCW"};
			for (int i = 0; i < 4; ++i)
			{
				if (i > 0)
				{
					ImGui::SameLine();
				}
				if (ImGui::Button(stepLabels[i], ImVec2(rotBtnW, 20.0f)))
				{
					rotateClusterByDegrees(stepAngles[i]);
				}
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("%s", stepTips[i]);
				}
			}
			if (!canRotate)
			{
				ImGui::EndDisabled();
			}

			if (m_isRelaxing)
			{
				ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Relaxing... (drift: %.4f, step %d)",
								   m_relaxationMaxDrift, m_relaxationStepCount);
			}
			else if (m_relaxationStable)
			{
				ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), "Status: Stable");
			}
			else
			{
				ImGui::TextDisabled("Status: Idle");
			}

			if (!m_links.empty() || m_balls.size() >= 2)
			{
				if (stats.overlappingPairs > 0 && stats.strainedLinks > 0)
				{
					ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.32f, 1.0f), "Overlap: %zu pair(s) | Strain: %zu link(s)",
									   stats.overlappingPairs, stats.strainedLinks);
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("Overlapping rigidbodies (< %.1f) or strained constraints exist. Use Relax "
										  "Distances.",
										  BALL_DIAMETER);
					}
				}
				else if (stats.overlappingPairs > 0)
				{
					ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.32f, 1.0f), "Overlap: %zu pair(s) (< %.1f)",
									   stats.overlappingPairs, BALL_DIAMETER);
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("Some rigidbodies overlap (< %.1f). Use Relax Distances to separate them.",
										  BALL_DIAMETER);
					}
				}
				else if (stats.strainedLinks > 0)
				{
					ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.25f, 1.0f), "Strain: %zu link(s) (max err %.3f)",
									   stats.strainedLinks, stats.maxError);
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("Some constraints do not match the current geometry or minimum length. Use "
										  "Relax Distances or "
										  "Match Cur Dist.");
					}
				}
				else if (!m_links.empty())
				{
					ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), "Constraints: All feasible");
				}
			}

			if (ImGui::TreeNode("Relaxation Settings"))
			{
				ImGui::SliderFloat("Repulsion", &m_repulsionStrength, 1.0f, 20.0f, "%.1f");
				ImGui::SliderFloat("Speed", &m_relaxationSpeed, 0.2f, 3.0f, "%.1f");
				ImGui::TreePop();
			}
		}

		void renderEmptyInspector()
		{
			ImGui::Spacing();
			ImGui::TextDisabled("Nothing selected");
			ImGui::Separator();
			ImGui::TextWrapped(
				"Use Select [1] to click dots, links, or shapes. Drag empty space to box-select dots, and press "
				"Delete / Backspace / X to remove the selection.");
			ImGui::Spacing();
			ImGui::TextDisabled("Dots: %zu   Links: %zu   Shapes: %zu", m_balls.size(), m_links.size(),
								m_shapes.size());
			ImGui::Spacing();
			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float halfW = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
			if (ImGui::Button("Frame Cluster [F]", ImVec2(halfW, 24.0f)))
			{
				frameCluster();
			}
			ImGui::SameLine();
			if (ImGui::Button("Shapes Tab", ImVec2(halfW, 24.0f)))
			{
				requestSideTab(SideTab::Shapes);
			}
		}

		void renderSidePanel()
		{
			const int winW = Display::width > 0 ? Display::width : 1280;
			const int winH = Display::height > 0 ? Display::height : 800;

			const float panelH = (std::max)(0.0f, static_cast<float>(winH) - m_menuBarHeight);

			ImGui::SetNextWindowPos(ImVec2(static_cast<float>(winW) - PANEL_WIDTH, m_menuBarHeight), ImGuiCond_Always);
			ImGui::SetNextWindowSize(ImVec2(PANEL_WIDTH, panelH), ImGuiCond_Always);

			const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
										   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
										   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoNavFocus |
										   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

			ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
			ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.115f, 0.115f, 0.125f, 1.0f));

			if (ImGui::Begin("##ClusterPanel", nullptr, flags))
			{
				m_uiHoveredLink = static_cast<Entity>(-1);
				m_uiHoveredShape = INVALID_ENTITY;

				if (ImGui::BeginTabBar("##ClusterSideTabs"))
				{
					auto tabFlagsFor = [&](SideTab tab) -> ImGuiTabItemFlags
					{
						if (m_requestedSideTab == static_cast<int>(tab))
						{
							m_requestedSideTab = -1;
							return ImGuiTabItemFlags_SetSelected;
						}
						return 0;
					};

					if (ImGui::BeginTabItem("Inspector###InspectorTab", nullptr, tabFlagsFor(SideTab::Inspector)))
					{
						m_activeSideTab = SideTab::Inspector;
						if (ImGui::BeginChild("##InspectorTabScroll", ImVec2(0.0f, 0.0f), false))
						{
							if (!m_selectedBalls.empty())
							{
								renderSelectedBallsInspector();
							}
							else if (!m_selectedLinkConstraints.empty())
							{
								renderSelectedLinkInspector();
							}
							else if (isValidEntityId(m_selectedShape) &&
									 m_tempRegistry->isEntityAlive(m_selectedShape) &&
									 m_tempRegistry->hasComponent<Shape>(m_selectedShape))
							{
								renderSelectedShapeInspector();
							}
							else
							{
								renderEmptyInspector();
							}
						}
						ImGui::EndChild();
						ImGui::EndTabItem();
					}

					char shapesTabLabel[48]{};
					std::snprintf(shapesTabLabel, sizeof(shapesTabLabel), "Shapes (%zu)###ShapesTab", m_shapes.size());
					if (ImGui::BeginTabItem(shapesTabLabel, nullptr, tabFlagsFor(SideTab::Shapes)))
					{
						m_activeSideTab = SideTab::Shapes;
						if (ImGui::BeginChild("##ShapesTabScroll", ImVec2(0.0f, 0.0f), false))
						{
							renderShapesTab();
						}
						ImGui::EndChild();
						ImGui::EndTabItem();
					}

					char linksTabLabel[48]{};
					std::snprintf(linksTabLabel, sizeof(linksTabLabel), "Links (%zu)###LinksTab", m_links.size());
					if (ImGui::BeginTabItem(linksTabLabel, nullptr, tabFlagsFor(SideTab::Links)))
					{
						m_activeSideTab = SideTab::Links;
						if (ImGui::BeginChild("##LinksTabScroll", ImVec2(0.0f, 0.0f), false))
						{
							renderLinksTab();
						}
						ImGui::EndChild();
						ImGui::EndTabItem();
					}

					if (ImGui::BeginTabItem("Cluster###ClusterTab", nullptr, tabFlagsFor(SideTab::Cluster)))
					{
						m_activeSideTab = SideTab::Cluster;
						if (ImGui::BeginChild("##ClusterTabScroll", ImVec2(0.0f, 0.0f), false))
						{
							renderClustersSection();
							ImGui::Spacing();
							renderMaterialsSection();
							ImGui::Spacing();
							renderStatsSection();
#ifdef __EMSCRIPTEN__
							ImGui::Spacing();
							renderWebFileSection();
#endif
						}
						ImGui::EndChild();
						ImGui::EndTabItem();
					}

					ImGui::EndTabBar();
				}
			}
			ImGui::End();

			ImGui::PopStyleColor();
			ImGui::PopStyleVar(3);

			// Frame the interactive viewport between top/bottom toolbars and the right panel.
			ImGui::GetForegroundDrawList()->AddRect(ImVec2(1.0f, viewportTop() + 1.0f),
													ImVec2(viewportWidth() - 1.0f, viewportBottom() - 1.0f),
													IM_COL32(60, 60, 66, 255));
		}

		void renderViewportContextMenu()
		{
			if (m_openViewportContextMenu)
			{
				m_cachedCustomShapeEntries =
					Shared::collectProjectCustomShapes(ToolsSession::getInstance().getActiveProjectRoot());
				ImGui::OpenPopup("ClusterViewportContextMenu");
				m_openViewportContextMenu = false;
			}

			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 4.0f));
			if (ImGui::BeginPopup("ClusterViewportContextMenu"))
			{
				vec2 spawnPos = m_contextMenuWorldPos;
				if (gridEnabled())
				{
					spawnPos = (m_grid == GridMode::Hex) ? nearestHexCellCenter(spawnPos)
														 : vec2(std::round(spawnPos.x / GRID_CELL) * GRID_CELL,
																std::round(spawnPos.y / GRID_CELL) * GRID_CELL);
				}

				if (hasAnySelection())
				{
					if (!m_selectedBalls.empty())
					{
						if (ImGui::MenuItem("Toggle Pin Selected", "P"))
						{
							togglePinSelectedOrHovered();
						}
						if (m_selectedBalls.size() == 2 && !linkExists(m_selectedBalls[0], m_selectedBalls[1]))
						{
							if (ImGui::MenuItem("Connect with Spring"))
							{
								addConstraintLink(m_selectedBalls[0], m_selectedBalls[1], LinkType::Spring);
							}
							if (ImGui::MenuItem("Connect with Distance"))
							{
								addConstraintLink(m_selectedBalls[0], m_selectedBalls[1], LinkType::Distance);
							}
						}
					}
					if (ImGui::MenuItem("Delete Selected", "Del / X"))
					{
						handleDeleteKey();
					}
					if (ImGui::MenuItem("Deselect", "Esc"))
					{
						clearAllSelection();
					}
					ImGui::Separator();
				}

				Shared::renderShapeCreationMenuItems(
					spawnPos, m_cachedCustomShapeEntries,
					[&](ShapeId shapeId)
					{
						const Entity created = addBuiltinShape(shapeId, &spawnPos);
						if (isValidEntityId(created) && m_activeSideTab != SideTab::Inspector &&
							m_activeSideTab != SideTab::Shapes)
						{
							requestSideTab(SideTab::Inspector);
						}
					},
					[&](const std::string& fullPath)
					{
						const Entity created = addCustomShape(fullPath, &spawnPos);
						if (isValidEntityId(created) && m_activeSideTab != SideTab::Inspector &&
							m_activeSideTab != SideTab::Shapes)
						{
							requestSideTab(SideTab::Inspector);
						}
					},
					[&]()
					{
						m_hasPendingCustomShapePos = true;
						m_pendingCustomShapePos = spawnPos;
						openCustomShapeDialog();
					},
					[&]()
					{
						if (ImGui::MenuItem("Dot"))
						{
							spawnBallAt(spawnPos);
						}
					});

				ImGui::EndPopup();
			}
			ImGui::PopStyleVar(2);
		}

		void renderControlsWindow()
		{
			if (!m_showControls)
			{
				return;
			}

			ImGui::SetNextWindowSize(ImVec2(450.0f, 380.0f), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowPos(ImVec2(40.0f, viewportTop() + 24.0f), ImGuiCond_FirstUseEver);
			if (ImGui::Begin("Cluster Editor - Controls", &m_showControls))
			{
				ImGui::TextWrapped("Top toolbar switches tools (1-5):");
				ImGui::BulletText("1 Select: click dot, link, or shape; drag to move; drag empty space to box-select "
								  "(Shift = multi-select)");
				ImGui::BulletText("  - Dragging a link sideways adjusts its rest distance (Shift = fine)");
				ImGui::BulletText("  - Hold Ctrl while dragging dots (or enable Grid Snap) to resize attached links");
				ImGui::BulletText("2 Add Dot: click to spawn a dot with the active material");
				ImGui::BulletText("3 Spring / 4 Distance: click A then B, or drag A -> B (Esc / RMB cancels)");
				ImGui::BulletText("5 Paint: click or drag across dots to repaint them");
				ImGui::Separator();
				ImGui::BulletText("Delete / Backspace / X: delete selected dot(s), link(s), or shape");
				ImGui::BulletText("P: pin / unpin selected dot(s) (or hovered dot; works during drag)");
				ImGui::BulletText("Ctrl+A: select all dots");
				ImGui::BulletText("F: frame cluster in viewport");
				ImGui::BulletText("G: cycle grid snap (Off / Square / Hex)");
				ImGui::BulletText("Esc: cancel pick/link/box-select, clear selection, or return to Select");
				ImGui::Separator();
				ImGui::TextWrapped("Right-click drag or middle-click drag pans the camera; mouse wheel zooms. "
								   "A quick right-click cancels a pending link or binding pick, or opens the "
								   "create/edit context menu.");
				ImGui::Separator();
				ImGui::BulletText("Ctrl+Z / Ctrl+Shift+Z (or Ctrl+Y): undo / redo");
				ImGui::BulletText("Ctrl+N / Ctrl+O / Ctrl+S: new / open / save .weirdcluster");
				ImGui::BulletText("Space: play / pause physics simulation  |  Q: back to previous editor");
			}
			ImGui::End();
		}

		static float stiffnessToNormalizedLog(float k)
		{
			const float clamped = (std::clamp)(k, STIFFNESS_MIN, STIFFNESS_MAX);
			const float minLog = std::log10(STIFFNESS_MIN);
			const float maxLog = std::log10(STIFFNESS_MAX);
			return (std::clamp)((std::log10(clamped) - minLog) / (maxLog - minLog), 0.0f, 1.0f);
		}

		static ImU32 stiffnessToColor(float k, uint8_t alpha = 255)
		{
			const float t = stiffnessToNormalizedLog(k);
			struct Stop
			{
				float pos;
				float r;
				float g;
				float b;
			};
			static constexpr Stop stops[] = {
				{0.00f, 80.0f, 145.0f, 255.0f},	 // Very soft: cool blue
				{0.30f, 45.0f, 220.0f, 210.0f},	 // Soft: cyan-teal
				{0.55f, 115.0f, 235.0f, 105.0f}, // Medium: emerald-lime
				{0.78f, 255.0f, 200.0f, 55.0f},	 // Firm: amber-gold
				{1.00f, 255.0f, 85.0f, 60.0f},	 // Stiff: orange-red
			};

			float r = stops[4].r;
			float g = stops[4].g;
			float b = stops[4].b;
			for (size_t i = 0; i + 1 < IM_ARRAYSIZE(stops); ++i)
			{
				if (t <= stops[i + 1].pos)
				{
					const float localT = (t - stops[i].pos) / (std::max)(1e-5f, stops[i + 1].pos - stops[i].pos);
					r = stops[i].r + (stops[i + 1].r - stops[i].r) * localT;
					g = stops[i].g + (stops[i + 1].g - stops[i].g) * localT;
					b = stops[i].b + (stops[i + 1].b - stops[i].b) * localT;
					break;
				}
			}

			return IM_COL32(static_cast<int>(std::round(r)), static_cast<int>(std::round(g)),
							static_cast<int>(std::round(b)), alpha);
		}

		static void formatFloatCompact(char* buf, size_t bufSize, float value, int maxDecimals = 5)
		{
			if (bufSize == 0)
			{
				return;
			}
			std::snprintf(buf, bufSize, "%.*f", maxDecimals, value);
			char* dot = std::strchr(buf, '.');
			if (dot == nullptr)
			{
				return;
			}
			size_t len = std::strlen(buf);
			while (len > static_cast<size_t>(dot - buf) + 3 && buf[len - 1] == '0')
			{
				buf[--len] = '\0';
			}
		}

		static void drawDashedLine(ImDrawList* drawList, ImVec2 a, ImVec2 b, ImU32 color, float thickness,
								   float dashLen = 8.0f, float gapLen = 5.0f)
		{
			const float dx = b.x - a.x;
			const float dy = b.y - a.y;
			const float totalLen = std::sqrt(dx * dx + dy * dy);
			if (totalLen < 1.0f)
			{
				return;
			}
			const float ux = dx / totalLen;
			const float uy = dy / totalLen;
			const float period = dashLen + gapLen;
			for (float d = 0.0f; d < totalLen; d += period)
			{
				const float dEnd = (std::min)(d + dashLen, totalLen);
				drawList->AddLine(ImVec2(a.x + ux * d, a.y + uy * d), ImVec2(a.x + ux * dEnd, a.y + uy * dEnd), color,
								  thickness);
			}
		}

		float getLinkStiffness(const DistanceLink& link) const
		{
			if (link.type == LinkType::Spring && m_tempRegistry != nullptr &&
				m_tempRegistry->hasComponent<Spring>(link.constraintEntity))
			{
				return m_tempRegistry->getComponent<Spring>(link.constraintEntity).stiffness;
			}
			return SPRING_STIFFNESS;
		}

		float getLinkCurrentDistance(const DistanceLink& link) const
		{
			if (m_tempRegistry == nullptr || !hasTransform(link.a) || !hasTransform(link.b))
			{
				return link.restDistance;
			}
			const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
			const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
			return glm::length(vec2(tb.position.x - ta.position.x, tb.position.y - ta.position.y));
		}

		bool hasTransform(Entity e) const
		{
			if (m_tempRegistry == nullptr)
			{
				return false;
			}
			auto arr = m_tempRegistry->getComponentArray<Transform>();
			return arr->hasData(e);
		}

		void renderSceneOverlay()
		{
			ImDrawList* drawList = ImGui::GetBackgroundDrawList();
			drawList->PushClipRect(ImVec2(0.0f, viewportTop()), ImVec2(viewportWidth(), viewportBottom()), true);
			renderGridOverlay(drawList);
			renderLinksOverlay(drawList);
			renderSelectionOverlay(drawList);
			renderFixedPinsOverlay(drawList);
			renderPendingConstraintOverlay(drawList);
			renderToolHoverOverlay(drawList);
			renderBindingOverlay(drawList);
			renderBallDragOverlay(drawList);
			renderRotatePivotOverlay(drawList);
			renderStiffnessLegendOverlay(drawList);
			renderSimulationBannerOverlay(drawList);
			drawList->PopClipRect();
		}

		bool isCtrlHeld() const
		{
			return (m_tempSvc != nullptr && m_tempSvc->input().getKey(Input::LeftCtrl)) || ImGui::GetIO().KeyCtrl;
		}

		bool isShiftHeld() const
		{
			return (m_tempSvc != nullptr && m_tempSvc->input().getKey(Input::LeftShift)) || ImGui::GetIO().KeyShift;
		}

		static vec2 rotateShapeLocalToWorld(vec2 center, vec2 local, float angle)
		{
			if (angle == 0.0f)
			{
				return center + local;
			}
			const float c = std::cos(angle);
			const float s = std::sin(angle);
			return vec2(center.x + c * local.x + s * local.y, center.y - s * local.x + c * local.y);
		}

		void drawShapeOutlineOverlay(ImDrawList* drawList, const Transform& cam, Entity e, ImU32 color,
									 float thickness) const
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr || !m_tempRegistry->isEntityAlive(e) ||
				!m_tempRegistry->hasComponent<Shape>(e))
			{
				return;
			}

			const auto& s = m_tempRegistry->getComponent<Shape>(e);
			auto toPx = [&](vec2 w) -> ImVec2 { return worldToImGuiScreen(cam, w); };
			auto drawPoly = [&](vec2 center, const vec2* verts, size_t count, float angle)
			{
				if (count > 8)
				{
					return;
				}
				std::array<ImVec2, 8> pts{};
				for (size_t i = 0; i < count; ++i)
				{
					pts[i] = toPx(rotateShapeLocalToWorld(center, verts[i], angle));
				}
				drawList->AddPolyline(pts.data(), static_cast<int>(count), color, ImDrawFlags_Closed, thickness);
			};

			switch (s.distanceFieldId)
			{
				case DefaultShapes::Circle:
				{
					const vec2 c(s.parameters[DefaultShapes::Circle::PosX], s.parameters[DefaultShapes::Circle::PosY]);
					const float extra = (std::max)(0.0f, s.parameters[DefaultShapes::Circle::OutlineThickness]);
					const float r = std::abs(s.parameters[DefaultShapes::Circle::Radius]) + extra;
					const ImVec2 cp = toPx(c);
					const float rp = (std::max)(3.0f, std::abs(toPx(c + vec2(r, 0.0f)).x - cp.x));
					drawList->AddCircle(cp, rp + 2.0f, color, 0, thickness);
					return;
				}
				case DefaultShapes::Box:
				{
					const vec2 c(s.parameters[DefaultShapes::Box::PosX], s.parameters[DefaultShapes::Box::PosY]);
					const float outline = (std::max)(0.0f, s.parameters[DefaultShapes::Box::OutlineThickness]);
					const float hx = std::abs(s.parameters[DefaultShapes::Box::SizeX]) + outline;
					const float hy = std::abs(s.parameters[DefaultShapes::Box::SizeY]) + outline;
					const float angle = s.parameters[DefaultShapes::Box::Angle];
					const vec2 verts[4] = {{-hx, -hy}, {hx, -hy}, {hx, hy}, {-hx, hy}};
					drawPoly(c, verts, 4, angle);
					return;
				}
				case DefaultShapes::Triangle:
				{
					const vec2 c(s.parameters[DefaultShapes::Triangle::PosX],
								 s.parameters[DefaultShapes::Triangle::PosY]);
					const float w = s.parameters[DefaultShapes::Triangle::Width];
					const float h = s.parameters[DefaultShapes::Triangle::Height];
					const float angle = s.parameters[DefaultShapes::Triangle::Angle];
					const float expand = (std::max)(0.0f, s.parameters[DefaultShapes::Triangle::OutlineThickness]);
					const float hSign = (h >= 0.0f) ? 1.0f : -1.0f;
					const float hw = std::abs(w) * 0.5f + expand;
					const float bot = -h / 3.0f - hSign * expand * 0.85f;
					const float top = (2.0f * h) / 3.0f + hSign * expand * 1.15f;
					const vec2 verts[3] = {{-hw, bot}, {hw, bot}, {0.0f, top}};
					drawPoly(c, verts, 3, angle);
					return;
				}
				case DefaultShapes::Ramp:
				{
					const vec2 c(s.parameters[DefaultShapes::Ramp::PosX], s.parameters[DefaultShapes::Ramp::PosY]);
					const float wi = s.parameters[DefaultShapes::Ramp::Width];
					const float he = s.parameters[DefaultShapes::Ramp::Height];
					const float sk = s.parameters[DefaultShapes::Ramp::Skew];
					const float angle = s.parameters[DefaultShapes::Ramp::Angle];
					const vec2 verts[4] = {{-wi, -sk - he}, {wi, sk - he}, {wi, sk + he}, {-wi, -sk + he}};
					drawPoly(c, verts, 4, angle);
					return;
				}
				case DefaultShapes::Line:
				{
					const ImVec2 p0 = toPx(
						vec2(s.parameters[DefaultShapes::Line::StartX], s.parameters[DefaultShapes::Line::StartY]));
					const ImVec2 p1 =
						toPx(vec2(s.parameters[DefaultShapes::Line::EndX], s.parameters[DefaultShapes::Line::EndY]));
					drawList->AddLine(p0, p1, color, thickness + 0.5f);
					drawList->AddCircleFilled(p0, 3.5f, color);
					drawList->AddCircleFilled(p1, 3.5f, color);
					return;
				}
				case DefaultShapes::SineWave:
				{
					const ImVec2 pCenter = toPx(vec2(cam.position.x, s.parameters[DefaultShapes::SineWave::Offset]));
					drawList->AddLine(ImVec2(0.0f, pCenter.y), ImVec2(viewportWidth(), pCenter.y), color, thickness);
					return;
				}
				case DefaultShapes::Star:
				{
					const vec2 c(s.parameters[DefaultShapes::Star::PosX], s.parameters[DefaultShapes::Star::PosY]);
					const float r = s.parameters[DefaultShapes::Star::Radius];
					const float disp = s.parameters[DefaultShapes::Star::Displacement];
					const float points = s.parameters[DefaultShapes::Star::Points];
					const float speed = s.parameters[DefaultShapes::Star::Speed];
					const float tNow = m_tempSvc->time().time();
					constexpr int kSteps = 64;
					constexpr float kTwoPi = 6.28318530718f;
					std::array<ImVec2, kSteps> pts{};
					for (int i = 0; i < kSteps; ++i)
					{
						const float theta = kTwoPi * (static_cast<float>(i) / static_cast<float>(kSteps));
						const float rad = (std::max)(0.05f, r - disp * std::sin(points * theta - speed * tNow));
						pts[i] = toPx(c + vec2(std::cos(theta) * rad, std::sin(theta) * rad));
					}
					drawList->AddPolyline(pts.data(), kSteps, color, ImDrawFlags_Closed, thickness);
					return;
				}
				default:
				{
					vec2 pos(s.parameters[0], s.parameters[1]);
					if (const auto* customData = m_tempSvc->shapes().getCustomShapeData(s.distanceFieldId))
					{
						int px = -1;
						int py = -1;
						bool hasNamed = false;
						Shared::findCustomShapePositionIndices(*customData, px, py, hasNamed);
						if (px != -1 && py != -1)
						{
							pos = vec2(s.parameters[px], s.parameters[py]);
						}
					}
					const ImVec2 cp = toPx(pos);
					drawList->AddCircle(cp, 10.0f, color, 0, thickness);
					drawList->AddLine(ImVec2(cp.x - 14.0f, cp.y), ImVec2(cp.x + 14.0f, cp.y), color, thickness);
					drawList->AddLine(ImVec2(cp.x, cp.y - 14.0f), ImVec2(cp.x, cp.y + 14.0f), color, thickness);
					return;
				}
			}
		}

		void renderSelectionOverlay(ImDrawList* drawList)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const float ballPx = (std::max)(4.0f, BALL_WORLD_RADIUS / worldPerPixel());

			// Selected dots
			for (Entity e : m_selectedBalls)
			{
				if (!isValidEntityId(e) || !hasTransform(e))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(e);
				const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
				drawList->AddCircle(c, ballPx + 4.5f, IM_COL32(12, 16, 22, 200), 0, 4.0f);
				drawList->AddCircle(c, ballPx + 4.5f, IM_COL32(95, 205, 255, 245), 0, 2.2f);
			}

			// Hovered shape outline (UI list hover or viewport hover in Select mode)
			Entity hoverShape = m_uiHoveredShape;
			if (!isValidEntityId(hoverShape) && m_toolMode == ToolMode::Select && m_leftAction == LeftAction::None &&
				!m_bindingPick.active && isMouseInViewport())
			{
				Entity hb = INVALID_ENTITY;
				int hl = -1;
				Entity hs = INVALID_ENTITY;
				pickViewportTarget(hb, hl, hs);
				hoverShape = hs;
			}
			if (isValidEntityId(hoverShape) && hoverShape != m_selectedShape)
			{
				drawShapeOutlineOverlay(drawList, cam, hoverShape, IM_COL32(255, 230, 110, 195), 1.6f);
			}

			// Selected shape outline
			if (isValidEntityId(m_selectedShape))
			{
				drawShapeOutlineOverlay(drawList, cam, m_selectedShape, IM_COL32(95, 205, 255, 235), 2.0f);
			}

			// Box-select marquee
			if (m_leftAction == LeftAction::BoxSelect)
			{
				const ImVec2 p0 = worldToImGuiScreen(cam, m_boxSelectStartWorld);
				const ImVec2 p1 = worldToImGuiScreen(cam, m_boxSelectCurrentWorld);
				if (std::hypot(p1.x - p0.x, p1.y - p0.y) >= 4.0f)
				{
					const ImVec2 rMin((std::min)(p0.x, p1.x), (std::min)(p0.y, p1.y));
					const ImVec2 rMax((std::max)(p0.x, p1.x), (std::max)(p0.y, p1.y));
					drawList->AddRectFilled(rMin, rMax, IM_COL32(80, 165, 255, 42));
					drawList->AddRect(rMin, rMax, IM_COL32(105, 190, 255, 230), 0.0f, 0, 1.5f);
				}
			}
		}

		void renderBallDragOverlay(ImDrawList* drawList) const
		{
			if (m_leftAction == LeftAction::DragBalls && m_dragHasMoved && isCtrlHeld())
			{
				const float rightEdge = viewportWidth() - 155.0f;
				drawTextPill(drawList, ImVec2((std::max)(12.0f, rightEdge), viewportTop() + 10.0f),
							 IM_COL32(18, 34, 44, 220), IM_COL32(85, 200, 240, 220), IM_COL32(210, 242, 255, 255),
							 "Resize Links (Ctrl)");
			}
			else if (m_leftAction == LeftAction::DragShape && m_draggingBoundShapeHint)
			{
				const ImVec2 mp = ImGui::GetIO().MousePos;
				drawTextPill(drawList, ImVec2(mp.x + 14.0f, mp.y - 24.0f), IM_COL32(42, 30, 14, 230),
							 IM_COL32(240, 185, 70, 230), IM_COL32(255, 235, 185, 255),
							 "Driven by bindings (move bound dot)");
			}
		}

		void renderRotatePivotOverlay(ImDrawList* drawList) const
		{
			if (!m_isRotatingDrag || m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const ImVec2 p = worldToImGuiScreen(cam, m_rotateStartCenter);
			const ImU32 pivotCol = IM_COL32(255, 225, 95, 235);
			drawList->AddCircle(p, 7.0f, pivotCol, 0, 2.0f);
			drawList->AddLine(ImVec2(p.x - 10.0f, p.y), ImVec2(p.x + 10.0f, p.y), pivotCol, 1.5f);
			drawList->AddLine(ImVec2(p.x, p.y - 10.0f), ImVec2(p.x, p.y + 10.0f), pivotCol, 1.5f);

			char angleBuf[32]{};
			std::snprintf(angleBuf, sizeof(angleBuf), "%.1f deg", m_rotateDragAngleDeg);
			drawTextPill(drawList, ImVec2(p.x + 12.0f, p.y - 12.0f), IM_COL32(18, 20, 24, 225), pivotCol,
						 IM_COL32(245, 245, 250, 255), angleBuf);
		}

		void renderGridOverlay(ImDrawList* drawList)
		{
			if (!gridEnabled())
			{
				return;
			}

			auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const float winW = static_cast<float>((std::max)(1, Display::width));
			const float winH = static_cast<float>((std::max)(1, Display::height));
			const float worldPerPixel = cam.position.z / (winH * 0.5f);
			if (GRID_CELL / worldPerPixel < 5.0f)
			{
				return; // too dense to be legible
			}

			const vec2 cornerA = ECS::Camera::screenPositionToWorldPosition2D(cam, vec2(0.0f, 0.0f));
			const vec2 cornerB = ECS::Camera::screenPositionToWorldPosition2D(cam, vec2(winW, winH));
			const float margin = GRID_CELL * 2.0f;
			const float minX = (std::min)(cornerA.x, cornerB.x) - margin;
			const float maxX = (std::max)(cornerA.x, cornerB.x) + margin;
			const float minY = (std::min)(cornerA.y, cornerB.y) - margin;
			const float maxY = (std::max)(cornerA.y, cornerB.y) + margin;

			const ImU32 color = IM_COL32(115, 135, 170, 60);

			auto toScreen = [&](vec2 world) -> ImVec2
			{
				const vec2 screen = ECS::Camera::worldPosition2DToScreenPosition(cam, world);
				return ImVec2(screen.x, winH - screen.y);
			};

			if (m_grid == GridMode::Square)
			{
				for (int x = static_cast<int>(std::floor(minX / GRID_CELL));
					 x <= static_cast<int>(std::ceil(maxX / GRID_CELL)); ++x)
				{
					const float wx = x * GRID_CELL;
					drawList->AddLine(toScreen(vec2(wx, minY)), toScreen(vec2(wx, maxY)), color);
				}
				for (int y = static_cast<int>(std::floor(minY / GRID_CELL));
					 y <= static_cast<int>(std::ceil(maxY / GRID_CELL)); ++y)
				{
					const float wy = y * GRID_CELL;
					drawList->AddLine(toScreen(vec2(minX, wy)), toScreen(vec2(maxX, wy)), color);
				}
				return;
			}

			// Hex grid: the centers form a triangular lattice. Draw its three
			// families of parallel lines so the hex arrangement is visible.
			const float h = HEX_ROW_HEIGHT;
			const float s3 = 0.86602540378f;
			const float diagonal = glm::length(vec2(maxX - minX, maxY - minY));
			const vec2 dirB(0.5f, s3);
			const vec2 dirC(0.5f, -s3);
			const vec2 normalB(-s3, 0.5f);
			const vec2 normalC(s3, 0.5f);

			// Family A: horizontal lines.
			for (int k = static_cast<int>(std::floor(minY / h)); k <= static_cast<int>(std::ceil(maxY / h)); ++k)
			{
				const float wy = k * h;
				drawList->AddLine(toScreen(vec2(minX, wy)), toScreen(vec2(maxX, wy)), color);
			}

			auto drawDiagonalFamily = [&](const vec2& normal, const vec2& direction)
			{
				const float c0 =
					(std::min)((std::min)(normal.x * minX + normal.y * minY, normal.x * maxX + normal.y * minY),
							   (std::min)(normal.x * minX + normal.y * maxY, normal.x * maxX + normal.y * maxY));
				const float c1 =
					(std::max)((std::max)(normal.x * minX + normal.y * minY, normal.x * maxX + normal.y * minY),
							   (std::max)(normal.x * minX + normal.y * maxY, normal.x * maxX + normal.y * maxY));
				for (int k = static_cast<int>(std::floor(c0 / h)); k <= static_cast<int>(std::ceil(c1 / h)); ++k)
				{
					const vec2 center = normal * (k * h);
					drawList->AddLine(toScreen(center - direction * diagonal), toScreen(center + direction * diagonal),
									  color);
				}
			};

			drawDiagonalFamily(normalB, dirB);
			drawDiagonalFamily(normalC, dirC);
		}

		ImVec2 worldToImGuiScreen(const Transform& cam, vec2 world) const
		{
			const float winH = static_cast<float>((std::max)(1, Display::height));
			const vec2 screen = ECS::Camera::worldPosition2DToScreenPosition(cam, world);
			return ImVec2(screen.x, winH - screen.y);
		}

		ImU32 materialToImColor(uint16_t materialId, uint8_t alpha = 255) const
		{
			if (m_tempSvc == nullptr)
			{
				return IM_COL32(255, 255, 255, alpha);
			}
			const vec4 c = m_tempSvc->materials2D().get(materialId).color;
			const auto toByte = [](float v) -> int
			{ return static_cast<int>((std::clamp)(std::round(v * 255.0f), 0.0f, 255.0f)); };
			return IM_COL32(toByte(c.x), toByte(c.y), toByte(c.z), alpha);
		}

		static void drawTextPill(ImDrawList* drawList, ImVec2 pos, ImU32 bgCol, ImU32 borderCol, ImU32 textCol,
								 const char* text)
		{
			const ImVec2 size = ImGui::CalcTextSize(text);
			const ImVec2 pad(6.0f, 3.0f);
			const ImVec2 pMin(pos.x, pos.y);
			const ImVec2 pMax(pos.x + size.x + pad.x * 2.0f, pos.y + size.y + pad.y * 2.0f);
			drawList->AddRectFilled(pMin, pMax, bgCol, 4.0f);
			drawList->AddRect(pMin, pMax, borderCol, 4.0f);
			drawList->AddText(ImVec2(pMin.x + pad.x, pMin.y + pad.y), textCol, text);
		}

		void renderFixedPinsOverlay(ImDrawList* drawList)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}

			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const float r = (std::clamp)(BALL_WORLD_RADIUS / worldPerPixel() * 0.55f, 4.5f, 12.0f);

			for (const auto& b : m_balls)
			{
				if (!hasTransform(b.entity) || !m_tempRegistry->hasComponent<RigidBody2D>(b.entity))
				{
					continue;
				}

				bool isPinned = m_tempRegistry->getComponent<RigidBody2D>(b.entity).isFixed;
				if (m_leftAction == LeftAction::DragBalls)
				{
					for (const auto& entry : m_draggedBalls)
					{
						if (entry.entity == b.entity)
						{
							isPinned = entry.keepFixed;
							break;
						}
					}
				}
				if (!isPinned)
				{
					continue;
				}

				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
				const ImVec2 pts[4] = {ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r),
									   ImVec2(c.x - r, c.y)};
				drawList->AddPolyline(pts, 4, IM_COL32(255, 220, 60, 235), ImDrawFlags_Closed, 2.0f);
				drawList->AddCircleFilled(c, 2.2f, IM_COL32(255, 220, 60, 240));
			}
		}

		void drawLinkRestExtentTicks(ImDrawList* drawList, ImVec2 sa, ImVec2 sb, float restDist, float worldPerPx,
									 ImU32 color) const
		{
			const float dx = sb.x - sa.x;
			const float dy = sb.y - sa.y;
			const float lenPx = std::sqrt(dx * dx + dy * dy);
			if (lenPx < 2.0f || worldPerPx <= 1e-6f)
			{
				return;
			}

			const float restPx = restDist / worldPerPx;
			if (std::abs(restPx - lenPx) < 3.0f)
			{
				return;
			}

			const float ux = dx / lenPx;
			const float uy = dy / lenPx;
			const float nx = -uy;
			const float ny = ux;
			const ImVec2 mid((sa.x + sb.x) * 0.5f, (sa.y + sb.y) * 0.5f);
			const float halfSpan = restPx * 0.5f;
			const ImVec2 tickA(mid.x - ux * halfSpan, mid.y - uy * halfSpan);
			const ImVec2 tickB(mid.x + ux * halfSpan, mid.y + uy * halfSpan);
			const float tickHalf = 5.5f;

			drawList->AddLine(ImVec2(tickA.x - nx * tickHalf, tickA.y - ny * tickHalf),
							  ImVec2(tickA.x + nx * tickHalf, tickA.y + ny * tickHalf), color, 1.8f);
			drawList->AddLine(ImVec2(tickB.x - nx * tickHalf, tickB.y - ny * tickHalf),
							  ImVec2(tickB.x + nx * tickHalf, tickB.y + ny * tickHalf), color, 1.8f);
		}

		void drawLinkSegment(ImDrawList* drawList, const Transform& cam, const DistanceLink& link, float worldPerPx,
							 bool isModifyMode, bool isSelected, bool isHovered, bool dimUnselected) const
		{
			if (!hasTransform(link.a) || !hasTransform(link.b))
			{
				return;
			}

			const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
			const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
			const ImVec2 sa = worldToImGuiScreen(cam, vec2(ta.position.x, ta.position.y));
			const ImVec2 sb = worldToImGuiScreen(cam, vec2(tb.position.x, tb.position.y));

			const bool isDist = (link.type == LinkType::Distance);
			const float k = isDist ? 1.0f : getLinkStiffness(link);
			float thickness = isDist ? 2.2f : (1.8f + 2.0f * stiffnessToNormalizedLog(k));
			if (isModifyMode)
			{
				thickness += 0.6f;
			}
			if (isSelected)
			{
				thickness += 1.0f;
			}
			if (isHovered)
			{
				thickness += 1.2f;
			}

			const bool dimmed = dimUnselected && !isSelected && !isHovered;
			const uint8_t coreAlpha = dimmed ? 105 : ((isSelected || isHovered) ? 255 : 225);
			const uint8_t casingAlpha = dimmed ? 65 : ((isSelected || isHovered) ? 215 : 145);

			if (isHovered)
			{
				drawList->AddLine(sa, sb, IM_COL32(255, 235, 85, 215), thickness + 7.5f);
			}
			else if (isSelected)
			{
				drawList->AddLine(sa, sb, IM_COL32(240, 248, 255, 165), thickness + 5.5f);
			}

			const ImU32 casingColor = IM_COL32(12, 14, 18, casingAlpha);
			const ImU32 coreColor = isDist ? IM_COL32(190, 232, 255, coreAlpha) : stiffnessToColor(k, coreAlpha);

			if (isDist)
			{
				drawDashedLine(drawList, sa, sb, casingColor, thickness + 1.8f, 9.0f, 5.0f);
				drawDashedLine(drawList, sa, sb, coreColor, thickness, 9.0f, 5.0f);
			}
			else
			{
				drawList->AddLine(sa, sb, casingColor, thickness + 1.8f);
				drawList->AddLine(sa, sb, coreColor, thickness);
			}

			if (isSelected || isHovered)
			{
				const ImU32 capCol = isHovered ? IM_COL32(255, 235, 90, 240) : IM_COL32(245, 250, 255, 235);
				drawList->AddCircleFilled(sa, 3.0f, IM_COL32(12, 14, 18, 220));
				drawList->AddCircleFilled(sb, 3.0f, IM_COL32(12, 14, 18, 220));
				drawList->AddCircleFilled(sa, 2.0f, capCol);
				drawList->AddCircleFilled(sb, 2.0f, capCol);
				drawLinkRestExtentTicks(drawList, sa, sb, link.restDistance, worldPerPx, capCol);
			}
		}

		void renderLinksOverlay(ImDrawList* drawList)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr || m_links.empty())
			{
				return;
			}

			Entity hoverConstraint = static_cast<Entity>(-1);
			if (m_leftAction == LeftAction::DragLink && m_modifyDragActive && isValidEntityId(m_draggedLinkConstraint))
			{
				hoverConstraint = m_draggedLinkConstraint;
			}
			else if (m_toolMode == ToolMode::Select && m_leftAction == LeftAction::None && !m_bindingPick.active &&
					 isMouseInViewport())
			{
				Entity hb = INVALID_ENTITY;
				int hl = -1;
				Entity hs = INVALID_ENTITY;
				pickViewportTarget(hb, hl, hs);
				if (hl >= 0 && hl < static_cast<int>(m_links.size()))
				{
					hoverConstraint = m_links[static_cast<size_t>(hl)].constraintEntity;
				}
			}

			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const float worldPerPx = worldPerPixel();
			const bool isSelectMode = (m_toolMode == ToolMode::Select);
			const bool hasSelection = !m_selectedLinkConstraints.empty();

			std::vector<size_t> selectedIndices;
			std::vector<size_t> hoveredIndices;

			for (size_t i = 0; i < m_links.size(); ++i)
			{
				const DistanceLink& link = m_links[i];
				const bool isHovered =
					(link.constraintEntity == m_uiHoveredLink) || (link.constraintEntity == hoverConstraint);
				const bool isSelected = isLinkSelected(link.constraintEntity);

				if (isHovered)
				{
					hoveredIndices.push_back(i);
				}
				else if (isSelected)
				{
					selectedIndices.push_back(i);
				}
				else
				{
					drawLinkSegment(drawList, cam, link, worldPerPx, isSelectMode, false, false, hasSelection);
				}
			}

			for (size_t idx : selectedIndices)
			{
				drawLinkSegment(drawList, cam, m_links[idx], worldPerPx, isSelectMode, true, false, hasSelection);
			}
			for (size_t idx : hoveredIndices)
			{
				const DistanceLink& link = m_links[idx];
				drawLinkSegment(drawList, cam, link, worldPerPx, isSelectMode, isLinkSelected(link.constraintEntity),
								true, hasSelection);
			}
		}

		void renderStiffnessLegendOverlay(ImDrawList* drawList) const
		{
			if (m_links.empty())
			{
				return;
			}

			const float viewBottom = viewportBottom();
			const float viewW = viewportWidth();
			if (viewBottom - viewportTop() < 80.0f || viewW < 280.0f)
			{
				return;
			}

			const float x0 = 12.0f;
			const float y0 = viewBottom - 36.0f;
			const float w = 260.0f;
			const float h = 26.0f;

			drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(16, 18, 22, 205), 4.0f);
			drawList->AddRect(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(75, 82, 95, 190), 4.0f);

			drawList->AddText(ImVec2(x0 + 7.0f, y0 + 6.0f), IM_COL32(200, 208, 220, 235), "k .001");

			const float barX0 = x0 + 50.0f;
			const float barY0 = y0 + 9.0f;
			const float barW = 104.0f;
			const float barH = 8.0f;
			const float segPos[5] = {0.0f, 0.30f, 0.55f, 0.78f, 1.0f};
			const ImU32 segCols[5] = {IM_COL32(80, 145, 255, 255), IM_COL32(45, 220, 210, 255),
									  IM_COL32(115, 235, 105, 255), IM_COL32(255, 200, 55, 255),
									  IM_COL32(255, 85, 60, 255)};

			for (int i = 0; i < 4; ++i)
			{
				const float sx0 = barX0 + barW * segPos[i];
				const float sx1 = barX0 + barW * segPos[i + 1];
				drawList->AddRectFilledMultiColor(ImVec2(sx0, barY0), ImVec2(sx1, barY0 + barH), segCols[i],
												  segCols[i + 1], segCols[i + 1], segCols[i]);
			}
			drawList->AddRect(ImVec2(barX0, barY0), ImVec2(barX0 + barW, barY0 + barH), IM_COL32(30, 34, 40, 220));
			drawList->AddText(ImVec2(barX0 + barW + 5.0f, y0 + 6.0f), IM_COL32(200, 208, 220, 235), "1.0");

			const float dashX0 = barX0 + barW + 34.0f;
			drawDashedLine(drawList, ImVec2(dashX0, y0 + 13.0f), ImVec2(dashX0 + 22.0f, y0 + 13.0f),
						   IM_COL32(190, 232, 255, 245), 2.2f, 5.0f, 3.0f);
			drawList->AddText(ImVec2(dashX0 + 26.0f, y0 + 6.0f), IM_COL32(190, 232, 255, 235), "Dist");
		}

		void renderPendingConstraintOverlay(ImDrawList* drawList)
		{
			if (!isValidEntityId(m_constraintStartBall) || !hasTransform(m_constraintStartBall))
			{
				return;
			}

			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const auto& t = m_tempRegistry->getComponent<Transform>(m_constraintStartBall);
			const vec2 startWorld(t.position.x, t.position.y);
			const ImVec2 center = worldToImGuiScreen(cam, startWorld);
			const ImU32 color =
				(m_toolMode == ToolMode::Distance) ? IM_COL32(85, 215, 255, 225) : IM_COL32(255, 175, 65, 225);
			const float ringRadius = (std::max)(8.0f, BALL_WORLD_RADIUS / worldPerPixel() + 5.0f);

			vec2 endWorld = getMouseWorldPosition();
			ImVec2 endScreen = ImGui::GetIO().MousePos;
			const Entity hoveredTarget = isMouseInViewport() ? pickBallAtMouse() : static_cast<Entity>(-1);
			if (isValidEntityId(hoveredTarget) && hoveredTarget != m_constraintStartBall && hasTransform(hoveredTarget))
			{
				const auto& tb = m_tempRegistry->getComponent<Transform>(hoveredTarget);
				endWorld = vec2(tb.position.x, tb.position.y);
				endScreen = worldToImGuiScreen(cam, endWorld);
			}

			drawList->AddCircle(center, ringRadius, color, 0, 2.5f);
			drawList->AddLine(center, endScreen, color, 2.5f);

			char distBuf[32]{};
			std::snprintf(distBuf, sizeof(distBuf), "d = %.2f", glm::length(endWorld - startWorld));
			const ImVec2 mid((center.x + endScreen.x) * 0.5f + 10.0f, (center.y + endScreen.y) * 0.5f - 12.0f);
			drawTextPill(drawList, mid, IM_COL32(20, 22, 26, 215), color, IM_COL32(240, 240, 245, 255), distBuf);
		}

		void renderToolHoverOverlay(ImDrawList* drawList)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr || m_bindingPick.active)
			{
				return;
			}

			const bool draggingLink = (m_leftAction == LeftAction::DragLink && m_modifyDragActive);
			if (!draggingLink && (m_leftAction != LeftAction::None || !isMouseInViewport()))
			{
				return;
			}

			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const float ballPx = (std::max)(4.0f, BALL_WORLD_RADIUS / worldPerPixel());
			const ImVec2 mouseScreen = ImGui::GetIO().MousePos;

			switch (m_toolMode)
			{
				case ToolMode::Select:
				{
					DistanceLink* target = draggingLink ? findLinkByConstraint(m_draggedLinkConstraint) : nullptr;
					Entity hoverBall = INVALID_ENTITY;
					if (target == nullptr && isMouseInViewport())
					{
						Entity hb = INVALID_ENTITY;
						int hl = -1;
						Entity hs = INVALID_ENTITY;
						pickViewportTarget(hb, hl, hs);
						hoverBall = hb;
						if (hl >= 0 && hl < static_cast<int>(m_links.size()))
						{
							target = &m_links[static_cast<size_t>(hl)];
						}
					}

					if (isValidEntityId(hoverBall) && !isBallSelected(hoverBall) && hasTransform(hoverBall))
					{
						const auto& t = m_tempRegistry->getComponent<Transform>(hoverBall);
						const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
						drawList->AddCircle(c, ballPx + 4.0f, IM_COL32(255, 230, 110, 220), 0, 2.0f);
					}
					else if (target != nullptr && hasTransform(target->a) && hasTransform(target->b))
					{
						const float k = getLinkStiffness(*target);
						const float curLen = getLinkCurrentDistance(*target);
						const ImU32 col = (target->type == LinkType::Distance) ? IM_COL32(190, 232, 255, 245)
																			   : stiffnessToColor(k, 255);
						char kBuf[24]{};
						formatFloatCompact(kBuf, sizeof(kBuf), k, 5);
						char label[96]{};
						if (target->type == LinkType::Distance)
						{
							if (std::abs(curLen - target->restDistance) > 0.01f)
							{
								std::snprintf(label, sizeof(label), "Distance  d=%.3f  (cur %.3f)",
											  target->restDistance, curLen);
							}
							else
							{
								std::snprintf(label, sizeof(label), "Distance  d=%.3f", target->restDistance);
							}
						}
						else
						{
							if (std::abs(curLen - target->restDistance) > 0.01f)
							{
								std::snprintf(label, sizeof(label), "Spring  d=%.3f  (cur %.3f)  k=%s",
											  target->restDistance, curLen, kBuf);
							}
							else
							{
								std::snprintf(label, sizeof(label), "Spring  d=%.3f  k=%s", target->restDistance, kBuf);
							}
						}
						drawTextPill(drawList, ImVec2(mouseScreen.x + 14.0f, mouseScreen.y - 24.0f),
									 IM_COL32(18, 20, 24, 232), col, IM_COL32(245, 245, 250, 255), label);
					}
					break;
				}
				case ToolMode::Add:
				{
					const vec2 rawPos = getMouseWorldPosition();
					const vec2 pos = computeNonOverlappingPlacement(rawPos, rawPos, static_cast<Entity>(-1));
					const ImVec2 p = worldToImGuiScreen(cam, pos);
					drawList->AddCircleFilled(p, ballPx,
											  materialToImColor(static_cast<uint16_t>(m_selectedMaterial), 75));
					drawList->AddCircle(p, ballPx, materialToImColor(static_cast<uint16_t>(m_selectedMaterial), 220), 0,
										2.0f);
					break;
				}
				case ToolMode::Spring:
				case ToolMode::Distance:
				{
					const Entity hoverBall = pickBallAtMouse();
					if (isValidEntityId(hoverBall) && hoverBall != m_constraintStartBall && hasTransform(hoverBall))
					{
						const auto& t = m_tempRegistry->getComponent<Transform>(hoverBall);
						const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
						const ImU32 col = (m_toolMode == ToolMode::Distance) ? IM_COL32(85, 215, 255, 225)
																			 : IM_COL32(255, 175, 65, 225);
						drawList->AddCircle(c, ballPx + 4.0f, col, 0, 2.5f);
					}
					break;
				}
				case ToolMode::Paint:
				{
					const Entity hoverBall = pickBallAtMouse();
					if (isValidEntityId(hoverBall) && hasTransform(hoverBall))
					{
						const auto& t = m_tempRegistry->getComponent<Transform>(hoverBall);
						const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
						drawList->AddCircle(c, ballPx + 4.0f,
											materialToImColor(static_cast<uint16_t>(m_selectedMaterial), 235), 0, 2.6f);
					}
					break;
				}
			}
		}

		void renderSimulationBannerOverlay(ImDrawList* drawList)
		{
			if (!m_isSimulating)
			{
				return;
			}
			const char* text = "SIMULATING (Preview)  |  Space: Pause & Rewind";
			drawTextPill(drawList, ImVec2(12.0f, viewportTop() + 10.0f), IM_COL32(45, 26, 14, 225),
						 IM_COL32(235, 130, 50, 235), IM_COL32(255, 230, 200, 255), text);
		}

		void renderMaterialsSection()
		{
			if (!ImGui::CollapsingHeader("Materials", ImGuiTreeNodeFlags_DefaultOpen))
			{
				return;
			}

			const float swatch = 26.0f;
			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float available = ImGui::GetContentRegionAvail().x;
			const int columns = (std::max)(1, static_cast<int>((available + spacing) / (swatch + spacing)));

			for (int i = 0; i < 16; ++i)
			{
				if (i % columns != 0)
				{
					ImGui::SameLine();
				}

				ImGui::PushID(i);

				const bool selected = (m_selectedMaterial == i);
				const vec4 color = m_tempSvc->materials2D().get(static_cast<uint16_t>(i)).color;

				if (selected)
				{
					ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.5f);
					ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
				}

				if (ImGui::ColorButton("##swatch", ImVec4(color.x, color.y, color.z, 1.0f),
									   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
									   ImVec2(swatch, swatch)))
				{
					m_selectedMaterial = i;
				}

				if (selected)
				{
					ImGui::PopStyleColor();
					ImGui::PopStyleVar();
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Material %d%s", i, selected ? " (selected)" : "");
				}

				ImGui::PopID();
			}

			ImGui::TextDisabled("Selected: material %d", m_selectedMaterial);
		}

		std::string ballLabel(Entity entity, SimulationID simId) const
		{
			if (m_tempSvc != nullptr && m_tempSvc->names().hasName(entity))
			{
				return m_tempSvc->names().getEntityName(entity);
			}
			if (simId != INVALID_SIMULATION_ID)
			{
				return "#" + std::to_string(simId.id);
			}
			return "e" + std::to_string(static_cast<unsigned int>(entity));
		}

		void rebuildLinkConstraint(DistanceLink& link, LinkType newType, float springStiffness)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr || !hasTransform(link.a) || !hasTransform(link.b))
			{
				return;
			}

			const Entity oldConstraintEnt = link.constraintEntity;
			if (m_draggedLinkConstraint == oldConstraintEnt)
			{
				m_draggedLinkConstraint = static_cast<Entity>(-1);
				m_hasPendingLinkDragUndo = false;
			}
			if (m_uiHoveredLink == oldConstraintEnt)
			{
				m_uiHoveredLink = static_cast<Entity>(-1);
			}

			m_tempRegistry->destroyEntity(oldConstraintEnt);
			m_tempRegistry->freeRemovedComponents();

			link.restDistance = (std::max)(link.restDistance, minAllowedLinkDistance(newType));
			Entity constraintEnt =
				createConstraintComponentEntity(link.a, link.b, newType, link.restDistance, springStiffness);
			if (constraintEnt == INVALID_ENTITY)
			{
				return;
			}

			for (Entity& selected : m_selectedLinkConstraints)
			{
				if (selected == oldConstraintEnt)
				{
					selected = constraintEnt;
				}
			}
			if (m_modifyPressedLink == oldConstraintEnt)
			{
				m_modifyPressedLink = constraintEnt;
			}

			link.type = newType;
			link.constraintEntity = constraintEnt;
		}

		bool isLinkSelected(Entity constraintEntity) const
		{
			if (!isValidEntityId(constraintEntity))
			{
				return false;
			}
			return std::find(m_selectedLinkConstraints.begin(), m_selectedLinkConstraints.end(), constraintEntity) !=
				   m_selectedLinkConstraints.end();
		}

		void clearLinkSelection()
		{
			m_selectedLinkConstraints.clear();
			m_syncedLinkPrimary = static_cast<Entity>(-1);
			m_syncedLinkSelCount = 0;
		}

		bool isBallSelected(Entity e) const
		{
			if (!isValidEntityId(e))
			{
				return false;
			}
			return std::find(m_selectedBalls.begin(), m_selectedBalls.end(), e) != m_selectedBalls.end();
		}

		Entity primarySelectedBall() const
		{
			return m_selectedBalls.empty() ? static_cast<Entity>(-1) : m_selectedBalls.front();
		}

		bool hasAnySelection() const
		{
			return !m_selectedBalls.empty() || !m_selectedLinkConstraints.empty() || isValidEntityId(m_selectedShape);
		}

		void requestSideTab(SideTab tab)
		{
			m_requestedSideTab = static_cast<int>(tab);
		}

		void clearBallSelection()
		{
			m_selectedBalls.clear();
			m_tagBufferEntity = static_cast<Entity>(-1);
			m_tagBuf[0] = '\0';
			m_newTagBuf[0] = '\0';
		}

		void clearShapeSelection()
		{
			m_selectedShape = INVALID_ENTITY;
			m_shapeNameEntity = INVALID_ENTITY;
		}

		void clearAllSelection()
		{
			clearBallSelection();
			clearLinkSelection();
			clearShapeSelection();
		}

		void selectSingleBall(Entity e)
		{
			clearLinkSelection();
			clearShapeSelection();
			clearBallSelection();
			if (isValidEntityId(e) && hasTransform(e))
			{
				m_selectedBalls.push_back(e);
			}
		}

		void toggleBallSelection(Entity e)
		{
			if (!isValidEntityId(e) || !hasTransform(e))
			{
				return;
			}
			clearLinkSelection();
			clearShapeSelection();
			auto it = std::find(m_selectedBalls.begin(), m_selectedBalls.end(), e);
			if (it != m_selectedBalls.end())
			{
				m_selectedBalls.erase(it);
				if (m_tagBufferEntity == e)
				{
					m_tagBufferEntity = static_cast<Entity>(-1);
				}
			}
			else
			{
				m_selectedBalls.push_back(e);
			}
		}

		void selectAllBalls()
		{
			clearLinkSelection();
			clearShapeSelection();
			clearBallSelection();
			m_selectedBalls.reserve(m_balls.size());
			for (const auto& b : m_balls)
			{
				if (isValidEntityId(b.entity) && hasTransform(b.entity))
				{
					m_selectedBalls.push_back(b.entity);
				}
			}
		}

		void selectShape(Entity shapeEnt)
		{
			clearBallSelection();
			clearLinkSelection();
			m_selectedShape = shapeEnt;
			m_shapeNameEntity = INVALID_ENTITY;
		}

		void selectSingleLink(Entity constraintEntity)
		{
			clearBallSelection();
			clearShapeSelection();
			clearLinkSelection();
			if (isValidEntityId(constraintEntity) && findLinkByConstraint(constraintEntity) != nullptr)
			{
				m_selectedLinkConstraints.push_back(constraintEntity);
			}
		}

		void toggleLinkSelection(Entity constraintEntity)
		{
			if (!isValidEntityId(constraintEntity))
			{
				return;
			}
			clearBallSelection();
			clearShapeSelection();
			auto it = std::find(m_selectedLinkConstraints.begin(), m_selectedLinkConstraints.end(), constraintEntity);
			if (it != m_selectedLinkConstraints.end())
			{
				m_selectedLinkConstraints.erase(it);
			}
			else if (findLinkByConstraint(constraintEntity) != nullptr)
			{
				m_selectedLinkConstraints.push_back(constraintEntity);
			}
		}

		void pruneSelections()
		{
			m_selectedBalls.erase(std::remove_if(m_selectedBalls.begin(), m_selectedBalls.end(), [this](Entity ent)
												 { return !isValidEntityId(ent) || !hasTransform(ent); }),
								  m_selectedBalls.end());
			pruneLinkSelection();
			if (isValidEntityId(m_selectedShape) &&
				(m_tempRegistry == nullptr || !m_tempRegistry->isEntityAlive(m_selectedShape) ||
				 !m_tempRegistry->hasComponent<Shape>(m_selectedShape)))
			{
				clearShapeSelection();
			}
		}

		void deleteSelectedBalls()
		{
			pruneSelections();
			if (m_selectedBalls.empty() || m_tempRegistry == nullptr)
			{
				return;
			}
			pushUndoState();
			const std::vector<Entity> targets = m_selectedBalls;
			for (Entity e : targets)
			{
				removeBall(e);
			}
			clearBallSelection();
		}

		void pruneLinkSelection()
		{
			m_selectedLinkConstraints.erase(
				std::remove_if(m_selectedLinkConstraints.begin(), m_selectedLinkConstraints.end(), [this](Entity ent)
							   { return !isValidEntityId(ent) || findLinkByConstraint(ent) == nullptr; }),
				m_selectedLinkConstraints.end());
		}

		std::vector<size_t> collectSelectedLinkIndices()
		{
			pruneLinkSelection();
			std::vector<size_t> indices;
			indices.reserve(m_selectedLinkConstraints.size());
			for (size_t i = 0; i < m_links.size(); ++i)
			{
				if (isLinkSelected(m_links[i].constraintEntity))
				{
					indices.push_back(i);
				}
			}
			return indices;
		}

		void selectLinksByFilter(LinkFilterMode filter)
		{
			clearLinkSelection();
			for (const DistanceLink& link : m_links)
			{
				if (filter == LinkFilterMode::All ||
					(filter == LinkFilterMode::Springs && link.type == LinkType::Spring) ||
					(filter == LinkFilterMode::Distance && link.type == LinkType::Distance))
				{
					m_selectedLinkConstraints.push_back(link.constraintEntity);
				}
			}
		}

		void selectSpringsBySimilarStiffness(float referenceK)
		{
			clearLinkSelection();
			const float tol = (std::max)(0.0005f, referenceK * 0.12f);
			for (const DistanceLink& link : m_links)
			{
				if (link.type == LinkType::Spring && std::abs(getLinkStiffness(link) - referenceK) <= tol)
				{
					m_selectedLinkConstraints.push_back(link.constraintEntity);
				}
			}
		}

		void deleteSelectedLinks()
		{
			std::vector<size_t> indices = collectSelectedLinkIndices();
			if (indices.empty() || m_tempRegistry == nullptr)
			{
				return;
			}
			pushUndoState();
			for (auto it = indices.rbegin(); it != indices.rend(); ++it)
			{
				removeLinkAt(*it);
			}
			m_tempRegistry->freeRemovedComponents();
			clearLinkSelection();
		}

		void renderSelectedBallsInspector()
		{
			pruneSelections();
			if (m_selectedBalls.empty())
			{
				renderEmptyInspector();
				return;
			}

			if (m_selectedBalls.size() > 1)
			{
				size_t pinnedCount = 0;
				for (Entity e : m_selectedBalls)
				{
					if (isBallFixed(e))
					{
						++pinnedCount;
					}
				}
				ImGui::Text("%zu dots selected", m_selectedBalls.size());
				ImGui::TextDisabled("%zu pinned, %zu free", pinnedCount, m_selectedBalls.size() - pinnedCount);
				ImGui::Separator();

				const float spacing = ImGui::GetStyle().ItemSpacing.x;
				const float halfW = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
				if (ImGui::Button("Pin All [P]", ImVec2(halfW, 24.0f)))
				{
					pushUndoState();
					for (Entity e : m_selectedBalls)
					{
						if (m_tempRegistry->hasComponent<RigidBody2D>(e))
						{
							auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
							rb.isFixed = true;
							m_tempRegistry->setComponentDirty(rb);
						}
					}
				}
				ImGui::SameLine();
				if (ImGui::Button("Unpin All", ImVec2(halfW, 24.0f)))
				{
					pushUndoState();
					for (Entity e : m_selectedBalls)
					{
						if (m_tempRegistry->hasComponent<RigidBody2D>(e))
						{
							auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
							rb.isFixed = false;
							m_tempRegistry->setComponentDirty(rb);
						}
					}
				}

				ImGui::Spacing();
				unsigned int batchMat = static_cast<unsigned int>((std::clamp)(m_selectedMaterial, 0, 15));
				if (m_tempRegistry->hasComponent<Dot>(m_selectedBalls.front()))
				{
					batchMat = m_tempRegistry->getComponent<Dot>(m_selectedBalls.front()).materialId;
				}
				if (Shared::renderMaterialSelector("Material", batchMat, m_tempSvc->materials2D()))
				{
					pushUndoState();
					for (Entity e : m_selectedBalls)
					{
						if (m_tempRegistry->hasComponent<Dot>(e))
						{
							auto& dot = m_tempRegistry->getComponent<Dot>(e);
							dot.materialId = batchMat;
						}
					}
					m_selectedMaterial = static_cast<int>(batchMat);
				}

				if (m_selectedBalls.size() == 2 && !linkExists(m_selectedBalls[0], m_selectedBalls[1]))
				{
					ImGui::Spacing();
					ImGui::SeparatorText("Connect Selected Pair");
					if (ImGui::Button("+ Spring", ImVec2(halfW, 24.0f)))
					{
						addConstraintLink(m_selectedBalls[0], m_selectedBalls[1], LinkType::Spring);
					}
					ImGui::SameLine();
					if (ImGui::Button("+ Distance", ImVec2(halfW, 24.0f)))
					{
						addConstraintLink(m_selectedBalls[0], m_selectedBalls[1], LinkType::Distance);
					}
				}

				ImGui::Spacing();
				ImGui::Separator();
				char delLabel[48]{};
				std::snprintf(delLabel, sizeof(delLabel), "Delete %zu Dots [Del]", m_selectedBalls.size());
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.2f, 0.2f, 1.0f));
				if (ImGui::Button(delLabel, ImVec2(halfW, 24.0f)))
				{
					deleteSelectedBalls();
					return;
				}
				ImGui::PopStyleColor();
				ImGui::SameLine();
				if (ImGui::Button("Deselect", ImVec2(halfW, 24.0f)))
				{
					clearBallSelection();
				}
				return;
			}

			const Entity sel = m_selectedBalls.front();
			if (m_tagBufferEntity != sel)
			{
				m_tagBufferEntity = sel;
				const std::string currentName = m_tempSvc->names().getEntityName(sel);
				std::snprintf(m_tagBuf, sizeof(m_tagBuf), "%s", currentName.c_str());
				m_newTagBuf[0] = '\0';
			}

			const SimulationID simId = getSimulationId(sel);
			ImGui::Text("Dot: entity %u (#%u)", static_cast<unsigned int>(sel), simId.id);
			ImGui::Separator();

			if (hasTransform(sel))
			{
				auto& t = m_tempRegistry->getComponent<Transform>(sel);
				float pos[2] = {t.position.x, t.position.y};
				if (ImGui::DragFloat2("Position", pos, 0.05f, -500.0f, 500.0f, "%.3f"))
				{
					if (!m_hasUiDragUndo)
					{
						m_uiDragUndoState = captureUndoState();
						m_hasUiDragUndo = true;
					}
					t.position.x = pos[0];
					t.position.y = pos[1];
					m_tempRegistry->setComponentDirty(t);
					ShapeBindingSystem::update(*m_tempRegistry);
				}
				if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
				{
					commitUndoState(m_uiDragUndoState);
					m_hasUiDragUndo = false;
				}
			}

			if (m_tempRegistry->hasComponent<RigidBody2D>(sel))
			{
				auto& rb = m_tempRegistry->getComponent<RigidBody2D>(sel);
				bool pinned = rb.isFixed;
				if (ImGui::Checkbox("Pinned (Fixed) [P]", &pinned))
				{
					pushUndoState();
					rb.isFixed = pinned;
					m_tempRegistry->setComponentDirty(rb);
				}
			}

			if (m_tempRegistry->hasComponent<Dot>(sel))
			{
				auto& dot = m_tempRegistry->getComponent<Dot>(sel);
				unsigned int mat = dot.materialId;
				if (Shared::renderMaterialSelector("Material", mat, m_tempSvc->materials2D()))
				{
					if (dot.materialId != mat)
					{
						pushUndoState();
						dot.materialId = mat;
					}
				}
			}

			// --- Unique Local Name ---
			ImGui::SeparatorText("Unique Name");
			ImGui::SetNextItemWidth(-1.0f);
			const bool submittedName = ImGui::InputTextWithHint("##name", "name (e.g. head, hand)", m_tagBuf,
																sizeof(m_tagBuf), ImGuiInputTextFlags_EnterReturnsTrue);
			const bool blurredName = ImGui::IsItemDeactivatedAfterEdit();

			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float buttonWidth = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
			const bool applyName =
				ImGui::Button("Apply Name", ImVec2(buttonWidth, 0.0f)) || submittedName || blurredName;
			ImGui::SameLine();
			const bool removeName = ImGui::Button("Clear Name", ImVec2(buttonWidth, 0.0f));

			if (applyName)
			{
				const std::string newName(m_tagBuf);
				const std::string oldName = m_tempSvc->names().getEntityName(sel);
				if (newName != oldName)
				{
					pushUndoState();
					if (newName.empty())
					{
						m_tempSvc->names().removeName(sel);
					}
					else
					{
						m_tempSvc->names().setName(sel, newName);
					}
				}
			}

			if (removeName)
			{
				if (m_tempSvc->names().hasName(sel))
				{
					pushUndoState();
					m_tempSvc->names().removeName(sel);
				}
				m_tagBuf[0] = '\0';
			}

			// --- Multi-Tags ---
			ImGui::SeparatorText("Tags");
			const auto& currentTags = m_tempSvc->tags().getTags(sel);
			if (currentTags.empty())
			{
				ImGui::TextDisabled("No tags attached");
			}
			else
			{
				std::string tagToRemove;
				for (const auto& tag : currentTags)
				{
					ImGui::BulletText("%s", tag.c_str());
					ImGui::SameLine();
					std::string btnId = "X##" + tag;
					if (ImGui::SmallButton(btnId.c_str()))
					{
						tagToRemove = tag;
					}
				}
				if (!tagToRemove.empty())
				{
					pushUndoState();
					m_tempSvc->tags().removeTag(sel, tagToRemove);
				}
			}

			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70.0f);
			const bool submittedTag = ImGui::InputTextWithHint(
				"##newTag", "add tag...", m_newTagBuf, sizeof(m_newTagBuf), ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::SameLine();
			if ((ImGui::Button("Add Tag", ImVec2(-1.0f, 0.0f)) || submittedTag) && m_newTagBuf[0] != '\0')
			{
				const std::string newTag(m_newTagBuf);
				const auto& tagsNow = m_tempSvc->tags().getTags(sel);
				if (std::find(tagsNow.begin(), tagsNow.end(), newTag) == tagsNow.end())
				{
					pushUndoState();
					m_tempSvc->tags().addTag(sel, newTag);
				}
				m_newTagBuf[0] = '\0';
			}

			// --- Connected Links ---
			std::vector<size_t> connected;
			for (size_t i = 0; i < m_links.size(); ++i)
			{
				if (m_links[i].a == sel || m_links[i].b == sel)
				{
					connected.push_back(i);
				}
			}
			if (!connected.empty())
			{
				ImGui::SeparatorText("Connected Links");
				for (size_t idx : connected)
				{
					const DistanceLink& link = m_links[idx];
					const Entity other = (link.a == sel) ? link.b : link.a;
					const SimulationID otherSim = (link.a == sel) ? link.simulationIdB : link.simulationIdA;
					char rowBuf[96]{};
					std::snprintf(rowBuf, sizeof(rowBuf), "%s %s  d=%.2f##conn%zu",
								  (link.type == LinkType::Distance) ? "[D]" : "[S]", ballLabel(other, otherSim).c_str(),
								  link.restDistance, idx);
					if (ImGui::Selectable(rowBuf, false))
					{
						selectSingleLink(link.constraintEntity);
						return;
					}
					if (ImGui::IsItemHovered())
					{
						m_uiHoveredLink = link.constraintEntity;
					}
				}
			}

			ImGui::Spacing();
			ImGui::Separator();
			const float actionBtnWidth = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.2f, 0.2f, 1.0f));
			if (ImGui::Button("Delete Dot [Del]", ImVec2(actionBtnWidth, 24.0f)))
			{
				pushUndoState();
				removeBall(sel);
				clearBallSelection();
				return;
			}
			ImGui::PopStyleColor();
			ImGui::SameLine();
			if (ImGui::Button("Deselect", ImVec2(actionBtnWidth, 24.0f)))
			{
				clearBallSelection();
			}
		}

		void renderSelectedLinkInspector()
		{
			std::vector<size_t> selectedIndices = collectSelectedLinkIndices();
			if (selectedIndices.empty())
			{
				ImGui::TextDisabled("No links selected.");
				return;
			}

			size_t springCount = 0;
			size_t distCount = 0;
			float firstDist = 0.0f;
			float minDist = 0.0f;
			float maxDist = 0.0f;
			float firstK = SPRING_STIFFNESS;
			float minK = STIFFNESS_MAX;
			float maxK = STIFFNESS_MIN;

			for (size_t i = 0; i < selectedIndices.size(); ++i)
			{
				const DistanceLink& link = m_links[selectedIndices[i]];
				if (i == 0)
				{
					firstDist = link.restDistance;
					minDist = link.restDistance;
					maxDist = link.restDistance;
				}
				else
				{
					minDist = (std::min)(minDist, link.restDistance);
					maxDist = (std::max)(maxDist, link.restDistance);
				}

				if (link.type == LinkType::Spring)
				{
					const float k = getLinkStiffness(link);
					if (springCount == 0)
					{
						firstK = k;
						minK = k;
						maxK = k;
					}
					else
					{
						minK = (std::min)(minK, k);
						maxK = (std::max)(maxK, k);
					}
					++springCount;
				}
				else
				{
					++distCount;
				}
			}

			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const bool canSameK = (springCount > 0);
			if (canSameK)
			{
				if (ImGui::SmallButton("Select Same k"))
				{
					selectSpringsBySimilarStiffness(firstK);
					selectedIndices = collectSelectedLinkIndices();
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Select all springs with matching stiffness k");
				}
				ImGui::SameLine();
			}
			if (ImGui::SmallButton("Deselect"))
			{
				clearLinkSelection();
				return;
			}

			// Sync text edit buffers whenever selection or external drag values change.
			const Entity primaryConstraint = m_links[selectedIndices[0]].constraintEntity;
			const bool selChanged =
				(m_syncedLinkPrimary != primaryConstraint) || (m_syncedLinkSelCount != selectedIndices.size());
			if (!m_distTextActive && (selChanged || std::abs(m_syncedLinkDist - firstDist) > 1e-4f))
			{
				formatFloatCompact(m_linkDistInputBuf, sizeof(m_linkDistInputBuf), firstDist, 3);
				m_syncedLinkDist = firstDist;
			}
			if (!m_stiffTextActive && (selChanged || std::abs(m_syncedLinkK - firstK) > 1e-6f))
			{
				formatFloatCompact(m_linkStiffInputBuf, sizeof(m_linkStiffInputBuf), firstK, 5);
				m_syncedLinkK = firstK;
			}
			m_syncedLinkPrimary = primaryConstraint;
			m_syncedLinkSelCount = selectedIndices.size();

			if (selectedIndices.size() == 1)
			{
				const DistanceLink& only = m_links[selectedIndices[0]];
				const std::string labelA = ballLabel(only.a, only.simulationIdA);
				const std::string labelB = ballLabel(only.b, only.simulationIdB);
				const float curLen = getLinkCurrentDistance(only);
				ImGui::Text("%s <-> %s", labelA.c_str(), labelB.c_str());
				ImGui::SameLine();
				ImGui::TextDisabled("(cur %.3f)", curLen);
			}
			else
			{
				ImGui::Text("%zu links (%zu Spring, %zu Dist)", selectedIndices.size(), springCount, distCount);
			}

			// Type switch across all selected links.
			const float halfW = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
			const bool allSprings = (springCount == selectedIndices.size());
			const bool allDists = (distCount == selectedIndices.size());
			if (allSprings)
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.42f, 0.14f, 1.0f));
			}
			if (ImGui::Button("Spring", ImVec2(halfW, 22.0f)) && !allSprings)
			{
				pushUndoState();
				const float targetK = (springCount > 0) ? firstK : SPRING_STIFFNESS;
				for (size_t idx : selectedIndices)
				{
					if (m_links[idx].type != LinkType::Spring)
					{
						rebuildLinkConstraint(m_links[idx], LinkType::Spring, targetK);
					}
				}
				m_syncedLinkK = -1.0f;
			}
			if (allSprings)
			{
				ImGui::PopStyleColor();
			}
			ImGui::SameLine();
			if (allDists)
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.45f, 0.65f, 1.0f));
			}
			if (ImGui::Button("Distance", ImVec2(halfW, 22.0f)) && !allDists)
			{
				pushUndoState();
				for (size_t idx : selectedIndices)
				{
					if (m_links[idx].type != LinkType::Distance)
					{
						rebuildLinkConstraint(m_links[idx], LinkType::Distance, SPRING_STIFFNESS);
					}
				}
			}
			if (allDists)
			{
				ImGui::PopStyleColor();
			}

			// Rest Distance exact editing
			ImGui::Spacing();
			const bool distUniform = (maxDist - minDist) <= 0.001f;
			if (!distUniform)
			{
				ImGui::Text("Rest Distance (mixed %.2f .. %.2f)", minDist, maxDist);
			}
			else
			{
				ImGui::Text("Rest Distance");
			}

			const float dragMinDist = (springCount == 0) ? BALL_DIAMETER : MIN_LINK_DISTANCE;
			float dragDist = firstDist;
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::DragFloat("##selDistDrag", &dragDist, 0.01f, dragMinDist, MAX_LINK_DISTANCE,
								 distUniform ? "%.3f" : "~ %.3f"))
			{
				if (!m_hasUiDragUndo)
				{
					m_uiDragUndoState = captureUndoState();
					m_hasUiDragUndo = true;
				}
				for (size_t idx : selectedIndices)
				{
					m_links[idx].restDistance =
						(std::clamp)(dragDist, minAllowedLinkDistance(m_links[idx].type), MAX_LINK_DISTANCE);
					applyLinkDistance(m_links[idx]);
				}
			}
			if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
			{
				commitUndoState(m_uiDragUndoState);
				m_hasUiDragUndo = false;
			}

			const float exactW = (std::max)(80.0f, ImGui::GetContentRegionAvail().x - 95.0f - spacing);
			ImGui::SetNextItemWidth(exactW);
			const bool distEnter =
				ImGui::InputTextWithHint("##selDistInput", "exact dist", m_linkDistInputBuf, sizeof(m_linkDistInputBuf),
										 ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue);
			m_distTextActive = ImGui::IsItemActive();
			const bool distBlurCommit = ImGui::IsItemDeactivatedAfterEdit();
			if (distEnter || distBlurCommit)
			{
				char* endPtr = nullptr;
				const float parsed = std::strtof(m_linkDistInputBuf, &endPtr);
				if (endPtr != m_linkDistInputBuf && std::isfinite(parsed))
				{
					pushUndoState();
					for (size_t idx : selectedIndices)
					{
						m_links[idx].restDistance =
							(std::clamp)(parsed, minAllowedLinkDistance(m_links[idx].type), MAX_LINK_DISTANCE);
						applyLinkDistance(m_links[idx]);
					}
					m_syncedLinkDist = -1.0f;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Match Cur", ImVec2(-1.0f, 0.0f)))
			{
				pushUndoState();
				for (size_t idx : selectedIndices)
				{
					resizeLinkToCurrentDistance(m_links[idx]);
				}
				m_syncedLinkDist = -1.0f;
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Set rest distance to current distance between endpoints");
			}

			// Fine distance nudges
			const float nudgeVals[4] = {-0.1f, -0.01f, 0.01f, 0.1f};
			const char* nudgeLabels[4] = {"-0.1", "-0.01", "+0.01", "+0.1"};
			const float nudgeW = (ImGui::GetContentRegionAvail().x - spacing * 3.0f) * 0.25f;
			for (int i = 0; i < 4; ++i)
			{
				if (i > 0)
				{
					ImGui::SameLine();
				}
				if (ImGui::Button(nudgeLabels[i], ImVec2(nudgeW, 20.0f)))
				{
					pushUndoState();
					for (size_t idx : selectedIndices)
					{
						m_links[idx].restDistance =
							(std::clamp)(m_links[idx].restDistance + nudgeVals[i],
										 minAllowedLinkDistance(m_links[idx].type), MAX_LINK_DISTANCE);
						applyLinkDistance(m_links[idx]);
					}
					m_syncedLinkDist = -1.0f;
				}
			}

			// Exact Stiffness controls (when springs are selected)
			if (springCount > 0)
			{
				ImGui::Spacing();
				const ImU32 kColU32 = stiffnessToColor(firstK, 255);
				const ImVec4 kColVec = ImGui::ColorConvertU32ToFloat4(kColU32);
				ImGui::ColorButton("##kSwatch", kColVec, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
								   ImVec2(14.0f, 14.0f));
				ImGui::SameLine();
				const bool kUniform = (maxK - minK) <= 1e-5f;
				if (!kUniform)
				{
					ImGui::Text("Stiffness k (%.4f .. %.4f)", minK, maxK);
				}
				else
				{
					ImGui::Text("Stiffness (k)");
				}

				float sliderK = firstK;
				ImGui::SetNextItemWidth(-1.0f);
				if (ImGui::SliderFloat("##selKLog", &sliderK, STIFFNESS_MIN, STIFFNESS_MAX,
									   kUniform ? "%.4f" : "~ %.4f", ImGuiSliderFlags_Logarithmic))
				{
					const float clampedK = (std::clamp)(sliderK, STIFFNESS_MIN, STIFFNESS_MAX);
					if (std::abs(clampedK - firstK) > 1e-6f || !kUniform)
					{
						if (!m_hasUiDragUndo)
						{
							m_uiDragUndoState = captureUndoState();
							m_hasUiDragUndo = true;
						}
						for (size_t idx : selectedIndices)
						{
							if (m_links[idx].type == LinkType::Spring)
							{
								rebuildLinkConstraint(m_links[idx], LinkType::Spring, clampedK);
							}
						}
					}
				}
				if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
				{
					commitUndoState(m_uiDragUndoState);
					m_hasUiDragUndo = false;
				}

				ImGui::SetNextItemWidth(-1.0f);
				const bool stiffEnter = ImGui::InputTextWithHint(
					"##selKInput", "exact k (0.001 - 1.0, Enter)", m_linkStiffInputBuf, sizeof(m_linkStiffInputBuf),
					ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue);
				m_stiffTextActive = ImGui::IsItemActive();
				const bool stiffBlurCommit = ImGui::IsItemDeactivatedAfterEdit();
				if (stiffEnter || stiffBlurCommit)
				{
					char* endPtr = nullptr;
					const float parsed = std::strtof(m_linkStiffInputBuf, &endPtr);
					if (endPtr != m_linkStiffInputBuf && std::isfinite(parsed))
					{
						const float clampedK = (std::clamp)(parsed, STIFFNESS_MIN, STIFFNESS_MAX);
						pushUndoState();
						for (size_t idx : selectedIndices)
						{
							if (m_links[idx].type == LinkType::Spring)
							{
								rebuildLinkConstraint(m_links[idx], LinkType::Spring, clampedK);
							}
						}
						m_syncedLinkK = -1.0f;
					}
				}

				const float presets[6] = {0.002f, 0.01f, 0.05f, 0.15f, 0.5f, 1.0f};
				const char* presetLabels[6] = {"0.002", "0.01", "0.05", "0.15", "0.5", "1.0"};
				const float presetW = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
				for (int i = 0; i < 6; ++i)
				{
					if (i % 3 != 0)
					{
						ImGui::SameLine();
					}
					const bool match = kUniform && std::abs(firstK - presets[i]) <= presets[i] * 0.04f;
					if (match)
					{
						ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.52f, 0.62f, 1.0f));
					}
					if (ImGui::Button(presetLabels[i], ImVec2(presetW, 20.0f)))
					{
						pushUndoState();
						for (size_t idx : selectedIndices)
						{
							if (m_links[idx].type == LinkType::Spring)
							{
								rebuildLinkConstraint(m_links[idx], LinkType::Spring, presets[i]);
							}
						}
						m_syncedLinkK = -1.0f;
					}
					if (match)
					{
						ImGui::PopStyleColor();
					}
				}
			}

			if (m_hasUiDragUndo && !ImGui::IsAnyItemActive())
			{
				commitUndoState(m_uiDragUndoState);
				m_hasUiDragUndo = false;
			}

			ImGui::Spacing();
			char delLabel[48]{};
			std::snprintf(delLabel, sizeof(delLabel), "Delete Selected (%zu)", selectedIndices.size());
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.2f, 0.2f, 1.0f));
			if (ImGui::Button(delLabel, ImVec2(-1.0f, 22.0f)))
			{
				deleteSelectedLinks();
			}
			ImGui::PopStyleColor();
		}

		void renderLinksTab()
		{
			size_t springCount = 0;
			for (const DistanceLink& link : m_links)
			{
				if (link.type == LinkType::Spring)
				{
					++springCount;
				}
			}
			const size_t distCount = m_links.size() - springCount;
			ImGui::TextDisabled("%zu total (%zu S, %zu D)", m_links.size(), springCount, distCount);
			if (m_links.empty())
			{
				ImGui::Spacing();
				ImGui::TextDisabled("No links yet. Use Spring [3] or Distance [4] to connect dots.");
				return;
			}

			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float thirdW = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
			const char* filterLabels[3] = {"All", "Springs", "Distance"};
			const LinkFilterMode filterModes[3] = {LinkFilterMode::All, LinkFilterMode::Springs,
												   LinkFilterMode::Distance};
			for (int i = 0; i < 3; ++i)
			{
				if (i > 0)
				{
					ImGui::SameLine();
				}
				const bool active = (m_linkFilter == filterModes[i]);
				if (active)
				{
					ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.58f, 1.0f));
				}
				if (ImGui::Button(filterLabels[i], ImVec2(thirdW, 22.0f)))
				{
					m_linkFilter = filterModes[i];
				}
				if (active)
				{
					ImGui::PopStyleColor();
				}
			}

			const float quarterW = (ImGui::GetContentRegionAvail().x - spacing * 3.0f) * 0.25f;
			if (ImGui::Button("Sel Shown", ImVec2(quarterW, 20.0f)))
			{
				clearBallSelection();
				clearShapeSelection();
				selectLinksByFilter(m_linkFilter);
			}
			ImGui::SameLine();
			if (ImGui::Button("Springs", ImVec2(quarterW, 20.0f)))
			{
				clearBallSelection();
				clearShapeSelection();
				selectLinksByFilter(LinkFilterMode::Springs);
			}
			ImGui::SameLine();
			if (ImGui::Button("Dist", ImVec2(quarterW, 20.0f)))
			{
				clearBallSelection();
				clearShapeSelection();
				selectLinksByFilter(LinkFilterMode::Distance);
			}
			ImGui::SameLine();
			const bool hasSel = !m_selectedLinkConstraints.empty();
			if (!hasSel)
			{
				ImGui::BeginDisabled();
			}
			if (ImGui::Button("Clear", ImVec2(quarterW, 20.0f)))
			{
				clearLinkSelection();
			}
			if (!hasSel)
			{
				ImGui::EndDisabled();
			}

			int removeIndex = -1;
			int clickedIndex = -1;

			ImGui::BeginChild("##LinksList", ImVec2(0.0f, 180.0f), true);
			for (int i = 0; i < static_cast<int>(m_links.size()); ++i)
			{
				const DistanceLink& link = m_links[static_cast<size_t>(i)];
				if (m_linkFilter == LinkFilterMode::Springs && link.type != LinkType::Spring)
				{
					continue;
				}
				if (m_linkFilter == LinkFilterMode::Distance && link.type != LinkType::Distance)
				{
					continue;
				}

				ImGui::PushID(i);
				bool rowHovered = false;
				const bool isSelected = isLinkSelected(link.constraintEntity);
				const bool isDist = (link.type == LinkType::Distance);
				const float k = isDist ? 1.0f : getLinkStiffness(link);
				const ImU32 dotU32 = isDist ? IM_COL32(190, 232, 255, 255) : stiffnessToColor(k, 255);

				const float availW = ImGui::GetContentRegionAvail().x;
				const float deleteBtnW = 20.0f;
				const float rowW = (std::max)(80.0f, availW - deleteBtnW - spacing);

				const std::string labelA = ballLabel(link.a, link.simulationIdA);
				const std::string labelB = ballLabel(link.b, link.simulationIdB);
				char rowText[96]{};
				if (isDist)
				{
					std::snprintf(rowText, sizeof(rowText), "  %s<->%s  d=%.2f [D]", labelA.c_str(), labelB.c_str(),
								  link.restDistance);
				}
				else
				{
					char kBuf[16]{};
					formatFloatCompact(kBuf, sizeof(kBuf), k, 4);
					std::snprintf(rowText, sizeof(rowText), "  %s<->%s  d=%.2f k=%s", labelA.c_str(), labelB.c_str(),
								  link.restDistance, kBuf);
				}

				const ImVec2 cursorScreen = ImGui::GetCursorScreenPos();
				if (ImGui::Selectable(rowText, isSelected, 0, ImVec2(rowW, 18.0f)))
				{
					clickedIndex = i;
				}
				rowHovered |= ImGui::IsItemHovered();

				ImDrawList* listDraw = ImGui::GetWindowDrawList();
				listDraw->AddCircleFilled(ImVec2(cursorScreen.x + 5.0f, cursorScreen.y + 9.0f), 4.0f, dotU32);

				ImGui::SameLine();
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.2f, 0.2f, 0.85f));
				if (ImGui::SmallButton("X"))
				{
					removeIndex = i;
				}
				rowHovered |= ImGui::IsItemHovered();
				ImGui::PopStyleColor();

				if (rowHovered)
				{
					m_uiHoveredLink = link.constraintEntity;
				}

				ImGui::PopID();
			}
			ImGui::EndChild();

			if (clickedIndex >= 0 && clickedIndex < static_cast<int>(m_links.size()))
			{
				const Entity ent = m_links[static_cast<size_t>(clickedIndex)].constraintEntity;
				if (ImGui::GetIO().KeyShift)
				{
					toggleLinkSelection(ent);
				}
				else
				{
					selectSingleLink(ent);
				}
			}

			if (removeIndex >= 0)
			{
				pushUndoState();
				removeLinkAt(static_cast<size_t>(removeIndex));
				m_tempRegistry->freeRemovedComponents();
			}

			if (!m_selectedLinkConstraints.empty())
			{
				ImGui::Spacing();
				ImGui::Separator();
				renderSelectedLinkInspector();
			}
		}

		void renderWebFileSection()
		{
			if (!ImGui::CollapsingHeader("Scene File", ImGuiTreeNodeFlags_DefaultOpen))
			{
				return;
			}

			ImGui::TextDisabled("Saved under assets/Organisms/");
			ImGui::SetNextItemWidth(-1.0f);
			ImGui::InputTextWithHint("##filename", "cluster.weirdcluster", m_fileNameBuf, sizeof(m_fileNameBuf));

			const float buttonWidth = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
			if (ImGui::Button("Save", ImVec2(buttonWidth, 0.0f)))
			{
				saveClusterFromName();
			}
			ImGui::SameLine();
			if (ImGui::Button("Load", ImVec2(buttonWidth, 0.0f)))
			{
				loadClusterFromName();
			}
		}

		void renderStatsSection()
		{
			if (!ImGui::CollapsingHeader("Stats"))
			{
				return;
			}

			ImGui::Text("Balls: %zu   Links: %zu   Shapes: %zu", m_balls.size(), m_links.size(), m_shapes.size());
			ImGui::Text("Gravity: %s", m_gravityEnabled ? "on" : "off");
			ImGui::Text("Grid: %s", gridModeName());
			ImGui::TextDisabled("File: %s", m_currentFilePath.empty() ? "(unsaved)" : m_currentFilePath.c_str());
		}

		const char* gridModeName() const
		{
			switch (m_grid)
			{
				case GridMode::Square:
					return "Square";
				case GridMode::Hex:
					return "Hex";
				case GridMode::Off:
				default:
					return "Off";
			}
		}

		void focusCameraOn(vec2 worldCenter, float distanceZ)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			const int winW = Display::width > 0 ? Display::width : 1280;
			const int winH = Display::height > 0 ? Display::height : 800;

			auto& camTransform = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			camTransform.position.z = (std::clamp)(distanceZ, CAMERA_MIN_DISTANCE, CAMERA_MAX_DISTANCE);

			const float halfW = static_cast<float>(winW) * 0.5f;
			const float halfH = static_cast<float>(winH) * 0.5f;
			const float viewCenterX = viewportWidth() * 0.5f;
			const float viewTop = viewportTop();
			const float viewBottom = viewportBottom();
			const float viewCenterY = viewTop + (viewBottom - viewTop) * 0.5f;
			const float bottomUpCenterY = static_cast<float>(winH) - viewCenterY;
			const float scale = camTransform.position.z / halfH;

			camTransform.position.x = worldCenter.x + (halfW - viewCenterX) * scale;
			camTransform.position.y = worldCenter.y + (halfH - bottomUpCenterY) * scale;
			m_tempRegistry->setComponentDirty(camTransform);
			m_cameraPosition = camTransform.position;
		}

		void centerCameraOnSceneView()
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			const auto& camTransform = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			focusCameraOn(vec2(0.0f), camTransform.position.z);
		}

		void frameCluster()
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			if (m_balls.empty())
			{
				centerCameraOnSceneView();
				return;
			}

			vec2 minPos((std::numeric_limits<float>::max)());
			vec2 maxPos(std::numeric_limits<float>::lowest());
			bool anyValid = false;

			for (const auto& b : m_balls)
			{
				if (!hasTransform(b.entity))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				minPos.x = (std::min)(minPos.x, t.position.x);
				minPos.y = (std::min)(minPos.y, t.position.y);
				maxPos.x = (std::max)(maxPos.x, t.position.x);
				maxPos.y = (std::max)(maxPos.y, t.position.y);
				anyValid = true;
			}

			if (!anyValid)
			{
				centerCameraOnSceneView();
				return;
			}

			const int winH = Display::height > 0 ? Display::height : 800;
			const float halfH = static_cast<float>(winH) * 0.5f;
			const float viewW = (std::max)(120.0f, viewportWidth());
			const float viewH = (std::max)(120.0f, viewportBottom() - viewportTop());

			const float spanX = (maxPos.x - minPos.x) + 4.0f;
			const float spanY = (maxPos.y - minPos.y) + 4.0f;
			const float zForX = spanX * halfH / (viewW * 0.85f);
			const float zForY = spanY * halfH / (viewH * 0.85f);

			focusCameraOn((minPos + maxPos) * 0.5f, (std::max)(15.0f, (std::max)(zForX, zForY)));
		}

		bool collectBallPositionsAndCentroid(std::vector<vec2>& outPositions, vec2& outCenter) const
		{
			outPositions.clear();
			outCenter = vec2(0.0f);
			if (m_tempRegistry == nullptr || m_balls.empty())
			{
				return false;
			}

			outPositions.resize(m_balls.size(), vec2(0.0f));
			size_t count = 0;
			for (size_t i = 0; i < m_balls.size(); ++i)
			{
				const Entity ent = m_balls[i].entity;
				if (!hasTransform(ent))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(ent);
				outPositions[i] = vec2(t.position.x, t.position.y);
				outCenter += outPositions[i];
				++count;
			}
			if (count == 0)
			{
				outPositions.clear();
				return false;
			}
			outCenter /= static_cast<float>(count);
			return true;
		}

		void writeBallPositionsToECS(const std::vector<vec2>& positions)
		{
			if (m_tempRegistry == nullptr)
			{
				return;
			}
			const size_t count = (std::min)(m_balls.size(), positions.size());
			for (size_t i = 0; i < count; ++i)
			{
				const Entity ent = m_balls[i].entity;
				if (hasTransform(ent))
				{
					auto& t = m_tempRegistry->getComponent<Transform>(ent);
					t.position.x = positions[i].x;
					t.position.y = positions[i].y;
					m_tempRegistry->setComponentDirty(t);
				}
				if (m_tempRegistry->hasComponent<RigidBody2D>(ent))
				{
					auto& rb = m_tempRegistry->getComponent<RigidBody2D>(ent);
					rb.velocity = vec2(0.0f);
					m_tempRegistry->setComponentDirty(rb);
				}
			}
		}

		void applyRotationFromPositions(const std::vector<vec2>& sourcePositions, vec2 center, float angleDeg)
		{
			if (sourcePositions.size() != m_balls.size())
			{
				return;
			}
			const float rad = glm::radians(angleDeg);
			const float cosA = std::cos(rad);
			const float sinA = std::sin(rad);

			std::vector<vec2> rotated(sourcePositions.size());
			for (size_t i = 0; i < sourcePositions.size(); ++i)
			{
				const vec2 rel = sourcePositions[i] - center;
				rotated[i] = center + vec2(rel.x * cosA - rel.y * sinA, rel.x * sinA + rel.y * cosA);
			}
			writeBallPositionsToECS(rotated);
			if (m_tempRegistry)
			{
				ShapeBindingSystem::update(*m_tempRegistry);
			}
		}

		void rotateClusterByDegrees(float angleDeg)
		{
			if (m_balls.size() < 2 || std::abs(angleDeg) < 1e-6f)
			{
				return;
			}

			std::vector<vec2> sourcePositions;
			vec2 center(0.0f);
			if (!collectBallPositionsAndCentroid(sourcePositions, center))
			{
				return;
			}

			pushUndoState();
			if (m_isRelaxing)
			{
				m_isRelaxing = false;
				m_relaxationVelocities.clear();
			}

			applyRotationFromPositions(sourcePositions, center, angleDeg);
		}

		void resetRotateDragState()
		{
			m_isRotatingDrag = false;
			m_hasRotateUndo = false;
			m_rotateDragAngleDeg = 0.0f;
			m_rotateStartPositions.clear();
		}

		void centerClusters(bool recordUndo = false)
		{
			if (m_balls.empty())
			{
				return;
			}

			// Don't shift if any ball is fixed
			for (const BallInfo& ball : m_balls)
			{
				if (m_tempRegistry->hasComponent<RigidBody2D>(ball.entity) &&
					m_tempRegistry->getComponent<RigidBody2D>(ball.entity).isFixed)
				{
					return;
				}
			}

			std::vector<vec2> positions;
			vec2 centroid(0.0f);
			if (!collectBallPositionsAndCentroid(positions, centroid))
			{
				return;
			}

			if (recordUndo)
			{
				pushUndoState();
			}

			for (vec2& p : positions)
			{
				p -= centroid;
			}
			writeBallPositionsToECS(positions);
		}

		void startRelaxation()
		{
			if (m_isSimulating)
			{
				setSimulation(false);
			}

			if (m_balls.empty())
			{
				return;
			}

			pushUndoState();
			centerClusters(false);
			m_isRelaxing = true;
			m_relaxationStable = false;
			m_relaxationStableFrames = 0;
			m_relaxationStepCount = 0;
			m_relaxationMaxDrift = 0.0f;
			m_relaxationVelocities.clear();
		}

		void centerAndRelaxClusters()
		{
			startRelaxation();
		}

		bool isBallFixed(Entity ent) const
		{
			return m_tempRegistry != nullptr && m_tempRegistry->hasComponent<RigidBody2D>(ent) &&
				   m_tempRegistry->getComponent<RigidBody2D>(ent).isFixed;
		}

		struct ConflictStats
		{
			size_t strainedLinks = 0;
			size_t overlappingPairs = 0;
			float maxError = 0.0f;
		};

		ConflictStats computeConstraintConflictStats() const
		{
			ConflictStats stats;
			for (const DistanceLink& link : m_links)
			{
				if (!hasTransform(link.a) || !hasTransform(link.b))
				{
					continue;
				}
				const float lenErr = std::abs(getLinkCurrentDistance(link) - link.restDistance);
				const float minDist = minAllowedLinkDistance(link.type);
				const float minErr = (link.restDistance < minDist - 0.01f) ? (minDist - link.restDistance) : 0.0f;
				const float err = (std::max)(lenErr, minErr);
				if (err > 0.01f)
				{
					++stats.strainedLinks;
				}
				stats.maxError = (std::max)(stats.maxError, err);
			}

			constexpr float OVERLAP_TOL_SQ = (BALL_DIAMETER - 0.01f) * (BALL_DIAMETER - 0.01f);
			for (size_t i = 0; i < m_balls.size(); ++i)
			{
				const Entity entA = m_balls[i].entity;
				if (!hasTransform(entA))
				{
					continue;
				}
				const bool fixedA = isBallFixed(entA);
				const auto& tA = m_tempRegistry->getComponent<Transform>(entA);
				const vec2 posA(tA.position.x, tA.position.y);

				for (size_t j = i + 1; j < m_balls.size(); ++j)
				{
					const Entity entB = m_balls[j].entity;
					if (!hasTransform(entB))
					{
						continue;
					}
					if (fixedA && isBallFixed(entB))
					{
						continue;
					}
					const auto& tB = m_tempRegistry->getComponent<Transform>(entB);
					const vec2 posB(tB.position.x, tB.position.y);
					if (glm::length2(posB - posA) < OVERLAP_TOL_SQ)
					{
						++stats.overlappingPairs;
					}
				}
			}
			return stats;
		}

		void applyAllCurrentDistances(bool recordUndo)
		{
			if (m_links.empty())
			{
				return;
			}
			if (recordUndo)
			{
				pushUndoState();
			}
			if (m_isRelaxing)
			{
				m_isRelaxing = false;
				m_relaxationVelocities.clear();
			}
			for (DistanceLink& link : m_links)
			{
				resizeLinkToCurrentDistance(link);
			}
			m_syncedLinkDist = -1.0f;
		}

		void relaxConstraintDistances()
		{
			solveDistanceLayout(false);
		}

		void minimizeConstraintDistances()
		{
			solveDistanceLayout(true);
		}

		void solveDistanceLayout(bool minimizeMode)
		{
			if (m_tempRegistry == nullptr || m_balls.size() < 2)
			{
				return;
			}

			pushUndoState();

			if (m_isRelaxing)
			{
				m_isRelaxing = false;
				m_relaxationVelocities.clear();
			}

			const size_t n = m_balls.size();
			std::vector<vec2> positions(n, vec2(0.0f));
			std::vector<bool> isFixed(n, false);
			std::unordered_map<Entity, size_t> entityToIndex;
			entityToIndex.reserve(n);

			vec2 initialFreeCentroid(0.0f);
			size_t freeCount = 0;
			for (size_t i = 0; i < n; ++i)
			{
				const Entity ent = m_balls[i].entity;
				entityToIndex[ent] = i;
				if (hasTransform(ent))
				{
					const auto& t = m_tempRegistry->getComponent<Transform>(ent);
					positions[i] = vec2(t.position.x, t.position.y);
				}
				if (isBallFixed(ent))
				{
					isFixed[i] = true;
				}
				else
				{
					initialFreeCentroid += positions[i];
					++freeCount;
				}
			}

			struct SolverLink
			{
				size_t ia = 0;
				size_t ib = 0;
				float restDistance = 1.0f;
				float weight = 1.0f;
			};

			std::vector<SolverLink> solverLinks;
			solverLinks.reserve(m_links.size());
			std::vector<bool> hasAnyLink(n, false);

			for (const DistanceLink& link : m_links)
			{
				auto itA = entityToIndex.find(link.a);
				auto itB = entityToIndex.find(link.b);
				if (itA == entityToIndex.end() || itB == entityToIndex.end() || itA->second == itB->second)
				{
					continue;
				}
				const size_t ia = itA->second;
				const size_t ib = itB->second;
				const float weight =
					(link.type == LinkType::Distance) ? 1.0f : (std::max)(0.01f, getLinkStiffness(link));
				// Rigidbodies cannot rest closer than touching diameter 1.0 without colliding.
				solverLinks.push_back({ia, ib, (std::max)(link.restDistance, BALL_DIAMETER), weight});
				hasAnyLink[ia] = true;
				hasAnyLink[ib] = true;
			}

			auto resolveNonOverlapContacts = [&](int passes)
			{
				for (int p = 0; p < passes; ++p)
				{
					for (size_t i = 0; i < n; ++i)
					{
						for (size_t j = i + 1; j < n; ++j)
						{
							if (isFixed[i] && isFixed[j])
							{
								continue;
							}
							const vec2 diff = positions[j] - positions[i];
							const float distSq = glm::length2(diff);
							if (distSq >= BALL_DIAMETER * BALL_DIAMETER)
							{
								continue;
							}
							float dist = std::sqrt(distSq);
							vec2 dir;
							if (dist < 1e-4f)
							{
								const float angle = static_cast<float>(i * 2.3999632f + j);
								dir = vec2(std::cos(angle), std::sin(angle));
								dist = 1e-4f;
							}
							else
							{
								dir = diff / dist;
							}
							const float overlap = BALL_DIAMETER - dist;
							if (isFixed[i])
							{
								positions[j] += dir * overlap;
							}
							else if (isFixed[j])
							{
								positions[i] -= dir * overlap;
							}
							else
							{
								positions[i] -= dir * (0.5f * overlap);
								positions[j] += dir * (0.5f * overlap);
							}
						}
					}
				}
			};

			if (freeCount > 0)
			{
				initialFreeCentroid /= static_cast<float>(freeCount);

				std::vector<vec2> prevPositions(n);
				std::vector<vec2> sumDisps(n, vec2(0.0f));
				std::vector<float> sumWeights(n, 0.0f);

				const int maxIters = minimizeMode ? 400 : 300;
				constexpr float STEP_DAMPING = 0.5f;
				constexpr float CONVERGE_EPS = 1e-4f;

				for (int iter = 0; iter < maxIters; ++iter)
				{
					prevPositions = positions;
					std::fill(sumDisps.begin(), sumDisps.end(), vec2(0.0f));
					std::fill(sumWeights.begin(), sumWeights.end(), 0.0f);

					auto accumulatePair =
						[&](size_t ia, size_t ib, vec2 diff, float targetDist, float weight, float fallbackSeed)
					{
						float dist = glm::length(diff);
						vec2 dir;
						if (dist < 1e-4f)
						{
							dir = vec2(std::cos(fallbackSeed), std::sin(fallbackSeed));
							dist = 1e-4f;
						}
						else
						{
							dir = diff / dist;
						}

						const float err = dist - targetDist;
						const float wA = isFixed[ia] ? 0.0f : 1.0f;
						const float wB = isFixed[ib] ? 0.0f : 1.0f;
						const vec2 corr = dir * (err / (wA + wB)) * weight;
						if (!isFixed[ia])
						{
							sumDisps[ia] += corr * wA;
							sumWeights[ia] += weight;
						}
						if (!isFixed[ib])
						{
							sumDisps[ib] -= corr * wB;
							sumWeights[ib] += weight;
						}
					};

					for (size_t li = 0; li < solverLinks.size(); ++li)
					{
						const SolverLink& sl = solverLinks[li];
						if (isFixed[sl.ia] && isFixed[sl.ib])
						{
							continue;
						}
						const vec2 diff = positions[sl.ib] - positions[sl.ia];
						if (minimizeMode)
						{
							if (glm::length2(diff) > BALL_DIAMETER * BALL_DIAMETER)
							{
								accumulatePair(sl.ia, sl.ib, diff, BALL_DIAMETER, 1.0f,
											   static_cast<float>(li) * 2.3999632f);
							}
						}
						else
						{
							accumulatePair(sl.ia, sl.ib, diff, sl.restDistance, sl.weight,
										   static_cast<float>(li) * 2.3999632f);
						}
					}

					if (minimizeMode)
					{
						for (size_t i = 0; i < n; ++i)
						{
							if (!isFixed[i] && !hasAnyLink[i])
							{
								constexpr float LOOSE_WEIGHT = 0.25f;
								sumDisps[i] += (initialFreeCentroid - positions[i]) * LOOSE_WEIGHT;
								sumWeights[i] += LOOSE_WEIGHT;
							}
						}
					}

					for (size_t i = 0; i < n; ++i)
					{
						if (isFixed[i] || sumWeights[i] <= 0.0f)
						{
							continue;
						}
						positions[i] += (sumDisps[i] / sumWeights[i]) * STEP_DAMPING;
					}

					// Separate all overlapping bodies (including linked pairs) back to touching diameter 1.0.
					resolveNonOverlapContacts(minimizeMode ? 4 : 2);

					float maxMove = 0.0f;
					for (size_t i = 0; i < n; ++i)
					{
						maxMove = (std::max)(maxMove, glm::length(positions[i] - prevPositions[i]));
					}
					if (maxMove < CONVERGE_EPS)
					{
						break;
					}
				}

				resolveNonOverlapContacts(8);

				if (freeCount == n)
				{
					vec2 finalCentroid(0.0f);
					for (size_t i = 0; i < n; ++i)
					{
						finalCentroid += positions[i];
					}
					finalCentroid /= static_cast<float>(n);
					const vec2 shift = initialFreeCentroid - finalCentroid;
					for (size_t i = 0; i < n; ++i)
					{
						positions[i] += shift;
					}
				}
			}

			writeBallPositionsToECS(positions);
			applyAllCurrentDistances(false);
			m_relaxationStable = true;
			WeirdEngine::Logger::log(minimizeMode
										 ? "[ClusterEditor] Minimized cluster distances cleanly without overlap."
										 : "[ClusterEditor] Relaxed constraint distances to feasible equilibrium.");
		}

		void stepRelaxation(float deltaTime)
		{
			if (m_balls.empty())
			{
				m_isRelaxing = false;
				return;
			}

			const size_t n = m_balls.size();
			std::vector<vec2> positions(n);
			std::vector<bool> isFixed(n, false);
			std::unordered_map<Entity, size_t> entityToIndex;

			for (size_t i = 0; i < n; ++i)
			{
				entityToIndex[m_balls[i].entity] = i;
				if (hasTransform(m_balls[i].entity))
				{
					const auto& t = m_tempRegistry->getComponent<Transform>(m_balls[i].entity);
					positions[i] = vec2(t.position.x, t.position.y);
				}
				if (m_tempRegistry->hasComponent<RigidBody2D>(m_balls[i].entity))
				{
					isFixed[i] = m_tempRegistry->getComponent<RigidBody2D>(m_balls[i].entity).isFixed;
				}
			}

			std::vector<vec2> forces(n, vec2(0.0f));

			// 1. Pairwise repulsion between rigid bodies
			for (size_t i = 0; i < n; ++i)
			{
				for (size_t j = i + 1; j < n; ++j)
				{
					const bool linked = linkExists(m_balls[i].entity, m_balls[j].entity);
					vec2 diff = positions[i] - positions[j];
					float dist = glm::length(diff);
					vec2 dir;
					if (dist < 0.0001f)
					{
						float angle = static_cast<float>(i * 2.3999632f + j);
						dir = vec2(std::cos(angle), std::sin(angle));
						dist = 0.0001f;
					}
					else
					{
						dir = diff / dist;
					}

					if (!linked)
					{
						float repForce = 0.0f;
						// Overlap spring force if balls penetrate
						if (dist < 1.0f)
						{
							repForce += 15.0f * (1.0f - dist);
						}
						// Non-bonded Coulomb-like repulsion
						constexpr float maxRepDist = 15.0f;
						if (dist < maxRepDist)
						{
							repForce += m_repulsionStrength / (dist * dist + 0.1f);
						}

						if (!isFixed[i])
						{
							forces[i] += dir * repForce;
						}
						if (!isFixed[j])
						{
							forces[j] -= dir * repForce;
						}
					}
					else
					{
						// For linked balls, prevent severe core penetration
						if (dist < 0.8f)
						{
							float overlapForce = 15.0f * (0.8f - dist);
							if (!isFixed[i])
							{
								forces[i] += dir * overlapForce;
							}
							if (!isFixed[j])
							{
								forces[j] -= dir * overlapForce;
							}
						}
					}
				}
			}

			// 2. Link restorative forces
			for (const auto& link : m_links)
			{
				auto itA = entityToIndex.find(link.a);
				auto itB = entityToIndex.find(link.b);
				if (itA == entityToIndex.end() || itB == entityToIndex.end())
				{
					continue;
				}
				size_t ia = itA->second;
				size_t ib = itB->second;

				vec2 diff = positions[ia] - positions[ib];
				float dist = glm::length(diff);
				vec2 dir;
				if (dist < 0.0001f)
				{
					dir = vec2(1.0f, 0.0f);
					dist = 0.0001f;
				}
				else
				{
					dir = diff / dist;
				}

				float deltaDist = dist - link.restDistance;

				if (link.type == LinkType::Spring)
				{
					float springK = SPRING_STIFFNESS * 20.0f;
					float f = -springK * deltaDist;
					if (!isFixed[ia])
					{
						forces[ia] += dir * f;
					}
					if (!isFixed[ib])
					{
						forces[ib] -= dir * f;
					}
				}
				else
				{
					float distK = CONSTRAINT_STIFFNESS * 40.0f;
					float f = -distK * deltaDist;
					if (!isFixed[ia])
					{
						forces[ia] += dir * f;
					}
					if (!isFixed[ib])
					{
						forces[ib] -= dir * f;
					}
				}
			}

			// 3. Overdamped integration
			const float dt = (std::clamp)(deltaTime, 0.001f, 0.033f) * m_relaxationSpeed;
			constexpr float maxStep = 0.08f;
			float maxDrift = 0.0f;

			for (size_t i = 0; i < n; ++i)
			{
				if (isFixed[i])
				{
					continue;
				}

				Entity ent = m_balls[i].entity;
				vec2 vel = m_relaxationVelocities[ent];
				vel += forces[i] * dt;
				vel *= (std::max)(0.0f, 1.0f - 8.0f * dt);

				vec2 disp = vel * dt;
				float stepLen = glm::length(disp);
				if (stepLen > maxStep)
				{
					disp = (disp / stepLen) * maxStep;
					vel = disp / dt;
				}

				positions[i] += disp;
				m_relaxationVelocities[ent] = vel;
				maxDrift = (std::max)(maxDrift, stepLen);
			}

			// 4. DistanceConstraint position-based correction pass
			for (const auto& link : m_links)
			{
				if (link.type != LinkType::Distance)
				{
					continue;
				}
				auto itA = entityToIndex.find(link.a);
				auto itB = entityToIndex.find(link.b);
				if (itA == entityToIndex.end() || itB == entityToIndex.end())
				{
					continue;
				}
				size_t ia = itA->second;
				size_t ib = itB->second;

				vec2 diff = positions[ia] - positions[ib];
				float dist = glm::length(diff);
				if (dist < 0.0001f)
				{
					continue;
				}
				vec2 dir = diff / dist;
				float error = dist - link.restDistance;
				constexpr float correctionRate = 0.5f;

				if (!isFixed[ia] && !isFixed[ib])
				{
					positions[ia] -= dir * (0.5f * error * correctionRate);
					positions[ib] += dir * (0.5f * error * correctionRate);
				}
				else if (!isFixed[ia])
				{
					positions[ia] -= dir * (error * correctionRate);
				}
				else if (!isFixed[ib])
				{
					positions[ib] += dir * (error * correctionRate);
				}
			}

			// 5. Keep centroid at origin if no fixed balls
			bool anyFixed = false;
			for (size_t i = 0; i < n; ++i)
			{
				if (isFixed[i])
				{
					anyFixed = true;
					break;
				}
			}

			if (!anyFixed)
			{
				vec2 centroid(0.0f);
				for (size_t i = 0; i < n; ++i)
				{
					centroid += positions[i];
				}
				centroid /= static_cast<float>(n);

				for (size_t i = 0; i < n; ++i)
				{
					positions[i] -= centroid;
				}
			}

			// 6. Write back positions to ECS
			for (size_t i = 0; i < n; ++i)
			{
				Entity ent = m_balls[i].entity;
				if (hasTransform(ent))
				{
					auto& t = m_tempRegistry->getComponent<Transform>(ent);
					t.position.x = positions[i].x;
					t.position.y = positions[i].y;
					m_tempRegistry->setComponentDirty(t);
				}
				if (m_tempRegistry->hasComponent<RigidBody2D>(ent))
				{
					auto& rb = m_tempRegistry->getComponent<RigidBody2D>(ent);
					rb.velocity = vec2(0.0f);
					m_tempRegistry->setComponentDirty(rb);
				}
			}
			if (m_tempRegistry)
			{
				ShapeBindingSystem::update(*m_tempRegistry);
			}

			// 7. Convergence check
			m_relaxationMaxDrift = maxDrift;
			m_relaxationStepCount++;

			constexpr float STABILITY_DRIFT_THRESHOLD = 0.0015f;
			if (maxDrift < STABILITY_DRIFT_THRESHOLD)
			{
				m_relaxationStableFrames++;
				if (m_relaxationStableFrames >= 25)
				{
					m_isRelaxing = false;
					m_relaxationStable = true;
					m_relaxationVelocities.clear();
					WeirdEngine::Logger::log("[ClusterEditor] Cluster reached stable relaxed position in " +
											 std::to_string(m_relaxationStepCount) + " steps.");
				}
			}
			else
			{
				m_relaxationStableFrames = 0;
				m_relaxationStable = false;
			}

			if (m_relaxationStepCount >= 600)
			{
				m_isRelaxing = false;
				m_relaxationStable = true;
				m_relaxationVelocities.clear();
				WeirdEngine::Logger::log("[ClusterEditor] Cluster relaxation finished (max steps reached).");
			}
		}

		void fitClustersToGrid()
		{
			if (!gridEnabled() || m_balls.empty())
			{
				return;
			}

			pushUndoState();

			for (const BallInfo& ball : m_balls)
			{
				snapBallToGrid(ball);
			}

			// Snap positions changed the geometry: resize every link to match it.
			applyAllCurrentDistances(false);
		}

		void snapBallToGrid(const BallInfo& ball)
		{
			if (!hasTransform(ball.entity))
			{
				return;
			}

			auto& t = m_tempRegistry->getComponent<Transform>(ball.entity);
			const vec2 snapped = snapToGrid(vec2(t.position.x, t.position.y), ball.entity);
			t.position.x = snapped.x;
			t.position.y = snapped.y;
			m_tempRegistry->setComponentDirty(t);

			if (m_tempRegistry->hasComponent<RigidBody2D>(ball.entity))
			{
				auto& rb = m_tempRegistry->getComponent<RigidBody2D>(ball.entity);
				rb.velocity = vec2(0.0f);
				m_tempRegistry->setComponentDirty(rb);
			}
			if (m_tempRegistry)
			{
				ShapeBindingSystem::update(*m_tempRegistry);
			}
		}

		ClusterSnapshotState captureClusterState() const
		{
			ClusterSnapshotState s;
			s.balls = m_balls;
			s.links = m_links;
			s.shapes = m_shapes;
			s.selectedBalls = m_selectedBalls;
			s.selectedShape = m_selectedShape;
			if (m_tempSvc)
			{
				for (const auto& ball : m_balls)
				{
					if (m_tempSvc->names().hasName(ball.entity))
					{
						s.names[ball.entity] = m_tempSvc->names().getEntityName(ball.entity);
					}
					const auto& tags = m_tempSvc->tags().getTags(ball.entity);
					if (!tags.empty())
					{
						s.tags[ball.entity] = tags;
					}
				}
				for (Entity shapeEnt : m_shapes)
				{
					if (m_tempSvc->names().hasName(shapeEnt))
					{
						s.names[shapeEnt] = m_tempSvc->names().getEntityName(shapeEnt);
					}
					const auto& tags = m_tempSvc->tags().getTags(shapeEnt);
					if (!tags.empty())
					{
						s.tags[shapeEnt] = tags;
					}
				}
			}
			return s;
		}

		void applyClusterState(const ClusterSnapshotState& s)
		{
			m_balls = s.balls;
			m_links = s.links;
			m_shapes = s.shapes;
			m_selectedBalls = s.selectedBalls;
			m_selectedShape = s.selectedShape;
			m_bindingPick = {};
			if (m_tempSvc)
			{
				for (const auto& [entity, name] : s.names)
				{
					m_tempSvc->names().setName(entity, name);
				}
				for (const auto& [entity, tags] : s.tags)
				{
					m_tempSvc->tags().removeAllTags(entity);
					for (const auto& tag : tags)
					{
						m_tempSvc->tags().addTag(entity, tag);
					}
				}
			}

			if (m_tempRegistry)
			{
				ShapeBindingSystem::update(*m_tempRegistry);
			}
			m_tempSvc->render().forceShaderRefresh2D();

			m_leftAction = LeftAction::None;
			m_draggedBalls.clear();
			m_draggedShape = INVALID_ENTITY;
			m_draggingBoundShapeHint = false;
			m_boxSelectBaseBalls.clear();
			m_constraintStartBall = static_cast<Entity>(-1);
			m_draggedLinkConstraint = static_cast<Entity>(-1);
			m_modifyPressPending = false;
			m_modifyDragActive = false;
			m_modifyPressedLink = static_cast<Entity>(-1);
			m_hasPendingBallDragUndo = false;
			m_resizedLinksDuringBallDrag = false;
			m_hasPendingShapeDragUndo = false;
			m_hasPendingLinkDragUndo = false;
			m_hasUiDragUndo = false;
			m_paintChangedAny = false;
			m_openViewportContextMenu = false;
			m_hasPendingCustomShapePos = false;
			resetRotateDragState();
			pruneSelections();
		}

		void toggleSimulation()
		{
			setSimulation(!m_isSimulating);
		}

		void setSimulation(bool enable)
		{
			if (m_isSimulating == enable)
			{
				return;
			}

			m_isSimulating = enable;

			if (m_tempSvc == nullptr)
			{
				return;
			}

			if (m_isSimulating)
			{
				if (m_leftAction == LeftAction::DragBalls)
				{
					for (const auto& entry : m_draggedBalls)
					{
						if (m_tempRegistry != nullptr && m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
						{
							auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
							rb.isFixed = entry.keepFixed;
							m_tempRegistry->setComponentDirty(rb);
						}
					}
					m_draggedBalls.clear();
				}
				m_leftAction = LeftAction::None;
				m_draggedShape = INVALID_ENTITY;
				m_draggingBoundShapeHint = false;
				m_boxSelectBaseBalls.clear();
				m_constraintStartBall = static_cast<Entity>(-1);
				m_draggedLinkConstraint = static_cast<Entity>(-1);
				m_modifyPressPending = false;
				m_modifyDragActive = false;
				m_modifyPressedLink = static_cast<Entity>(-1);
				m_bindingPick = {};
				m_openViewportContextMenu = false;
				m_hasPendingCustomShapePos = false;
				m_hasPendingBallDragUndo = false;
				m_resizedLinksDuringBallDrag = false;
				m_hasPendingShapeDragUndo = false;
				m_hasPendingLinkDragUndo = false;
				m_hasUiDragUndo = false;
				m_paintChangedAny = false;
				resetRotateDragState();

				if (m_isRelaxing)
				{
					m_isRelaxing = false;
					m_relaxationVelocities.clear();
				}

				// Take temporary snapshot before physics simulation
				m_playSnapshot = captureClusterState();
				m_hasPlaySnapshot = m_tempSvc->serialization().saveSnapshot("temp_cluster_editor.weirdsnap");

				m_tempSvc->physics().setGravity(m_gravityEnabled ? m_playGravity : 0.0f);
				m_tempSvc->physics().setDamping(m_playDamping);
				Logger::log("[ClusterEditor] Simulation started (play mode).");
			}
			else
			{
				vec3 savedCameraPos = m_cameraPosition;
				const Entity camEnt = m_tempSvc->render().getCameraEntity();
				if (m_tempRegistry != nullptr && m_tempRegistry->hasComponent<Transform>(camEnt))
				{
					savedCameraPos = m_tempRegistry->getComponent<Transform>(camEnt).position;
				}

				// Always revert to the pre-play snapshot on pause
				if (m_hasPlaySnapshot)
				{
					if (m_tempSvc->serialization().loadSnapshot("temp_cluster_editor.weirdsnap"))
					{
						applyClusterState(m_playSnapshot);
						Logger::log("[ClusterEditor] Simulation paused (design mode, reverted to snapshot).");
					}
					if (m_tempRegistry != nullptr && m_tempRegistry->hasComponent<Transform>(camEnt))
					{
						auto& camTransform = m_tempRegistry->getComponent<Transform>(camEnt);
						camTransform.position = savedCameraPos;
						m_tempRegistry->setComponentDirty(camTransform);
						m_cameraPosition = savedCameraPos;
					}
					m_hasPlaySnapshot = false;
				}

				m_tempSvc->physics().setGravity(0.0f);
				m_tempSvc->physics().setDamping(1.0f);
			}
		}

		void takeManualSnapshot()
		{
			if (m_tempSvc == nullptr)
			{
				return;
			}
			m_manualSnapshot = captureClusterState();
			m_tempSvc->serialization().saveSnapshot("dev.weirdsnap");
			m_hasManualSnapshot = true;
		}

		void restoreManualSnapshot()
		{
			if (m_tempSvc == nullptr || !m_hasManualSnapshot)
			{
				return;
			}
			if (m_isSimulating)
			{
				setSimulation(false);
			}
			pushUndoState();
			if (m_tempSvc->serialization().loadSnapshot("dev.weirdsnap"))
			{
				applyClusterState(m_manualSnapshot);
			}
		}

		bool canUndo() const
		{
			return !m_isSimulating && m_undoHistory.canUndo();
		}

		bool canRedo() const
		{
			return !m_isSimulating && m_undoHistory.canRedo();
		}

		void clearUndoHistory()
		{
			m_undoHistory.clear();
			m_hasPendingBallDragUndo = false;
			m_resizedLinksDuringBallDrag = false;
			m_hasPendingLinkDragUndo = false;
			m_hasUiDragUndo = false;
			resetRotateDragState();
		}

		ClusterUndoState captureUndoState() const
		{
			ClusterUndoState state;
			if (m_tempRegistry == nullptr)
			{
				return state;
			}

			state.sceneJson = SceneSerializer::serializeToJson(*const_cast<ClusterEditor*>(this), m_currentFilePath);
			state.sceneJson.erase("camera");
			state.sceneJson.erase("materials2D");

			for (size_t i = 0; i < m_balls.size(); ++i)
			{
				if (isBallSelected(m_balls[i].entity))
				{
					state.selectedBallIndices.push_back(i);
				}
			}
			for (size_t i = 0; i < m_shapes.size(); ++i)
			{
				if (m_shapes[i] == m_selectedShape)
				{
					state.selectedShapeIndex = static_cast<int>(i);
					break;
				}
			}
			for (size_t i = 0; i < m_links.size(); ++i)
			{
				if (isLinkSelected(m_links[i].constraintEntity))
				{
					state.selectedLinkIndices.push_back(i);
				}
			}

			return state;
		}

		void commitUndoState(const ClusterUndoState& snapshot)
		{
			if (m_isSimulating)
			{
				return;
			}
			m_undoHistory.push(snapshot);
		}

		void pushUndoState()
		{
			if (m_isSimulating || m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			commitUndoState(captureUndoState());
		}

		void undo()
		{
			if (m_isSimulating || !canUndo() || m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}

			ClusterUndoState target;
			if (m_undoHistory.undo(captureUndoState(), target))
			{
				applyUndoState(target);
			}
		}

		void redo()
		{
			if (m_isSimulating || !canRedo() || m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}

			ClusterUndoState target;
			if (m_undoHistory.redo(captureUndoState(), target))
			{
				applyUndoState(target);
			}
		}

		Entity createBallEntity(vec2 pos, unsigned int materialId, bool isFixed)
		{
			Entity e = m_tempRegistry->createEntity();
			if (e == INVALID_ENTITY)
			{
				return INVALID_ENTITY;
			}

			auto& t = m_tempRegistry->addComponent<Transform>(e);
			t.position = vec3(pos.x, pos.y, 0.0f);
			m_tempRegistry->setComponentDirty(t);

			auto& dot = m_tempRegistry->addComponent<Dot>(e);
			dot.materialId = materialId;

			auto& rb = m_tempRegistry->addComponent<RigidBody2D>(e);
			rb.isFixed = isFixed;
			if (isFixed)
			{
				m_tempRegistry->setComponentDirty(rb);
			}

			m_balls.push_back({e, rb.simulationId});
			return e;
		}

		Entity createConstraintComponentEntity(Entity a, Entity b, LinkType type, float restDistance, float stiffness)
		{
			Entity constraintEnt = m_tempRegistry->createEntity();
			if (constraintEnt == INVALID_ENTITY)
			{
				return INVALID_ENTITY;
			}

			if (type == LinkType::Distance)
			{
				auto& constraint = m_tempRegistry->addComponent<DistanceConstraint>(constraintEnt);
				constraint.entityA = a;
				constraint.entityB = b;
				constraint.distance = restDistance;
			}
			else
			{
				auto& spring = m_tempRegistry->addComponent<Spring>(constraintEnt);
				spring.entityA = a;
				spring.entityB = b;
				spring.stiffness = (std::clamp)(stiffness, 0.001f, 1.0f);
				spring.restDistance = restDistance;
			}
			return constraintEnt;
		}

		void syncResourceBasePath(const std::string& hintFilePath = "")
		{
			if (m_tempSvc == nullptr)
			{
				return;
			}
			std::string projectRoot = ToolsSession::getInstance().getActiveProjectRoot();
			if (projectRoot.empty() && !hintFilePath.empty())
			{
				projectRoot = ToolsSession::detectProjectRootFromAssetPath(hintFilePath);
			}
			if (!projectRoot.empty())
			{
				std::filesystem::path assetsDir = std::filesystem::path(projectRoot) / "assets";
				std::error_code ec;
				if (std::filesystem::exists(assetsDir, ec) && std::filesystem::is_directory(assetsDir, ec))
				{
					m_tempSvc->resources().setAssetsBasePath(assetsDir.generic_string() + "/");
				}
			}
		}

		void rebuildShapesOrder()
		{
			if (m_tempRegistry == nullptr)
			{
				return;
			}
			std::stable_sort(m_shapes.begin(), m_shapes.end(),
							 [&](Entity a, Entity b)
							 {
								 const bool ha =
									 m_tempRegistry->isEntityAlive(a) && m_tempRegistry->hasComponent<Shape>(a);
								 const bool hb =
									 m_tempRegistry->isEntityAlive(b) && m_tempRegistry->hasComponent<Shape>(b);
								 if (ha != hb)
									 return ha;
								 if (!ha)
									 return a < b;
								 const auto& sa = m_tempRegistry->getComponent<Shape>(a);
								 const auto& sb = m_tempRegistry->getComponent<Shape>(b);
								 if (sa.layer != sb.layer)
									 return sa.layer < sb.layer;
								 return sa.order < sb.order;
							 });
		}

		void rebuildTrackedEntitiesFromRegistry()
		{
			m_balls.clear();
			m_links.clear();
			m_shapes.clear();
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			const Entity camEntity = m_tempSvc->render().getCameraEntity();
			auto isEditorInternal = [&](Entity e) {
				return e == camEntity || !m_tempRegistry->isEntityAlive(e) ||
					   m_tempSvc->serialization().isBlacklisted(e);
			};

			auto dotArray = m_tempRegistry->getComponentArray<Dot>();
			auto rbArray = m_tempRegistry->getComponentArray<RigidBody2D>();
			if (dotArray && rbArray)
			{
				for (size_t i = 0; i < rbArray->getSize(); ++i)
				{
					Entity e = rbArray->getEntityAtIdx(i);
					if (isEditorInternal(e) || !dotArray->hasData(e))
						continue;
					m_balls.push_back({e, rbArray->getDataAtIdx(i).simulationId});
				}
			}

			auto springArray = m_tempRegistry->getComponentArray<Spring>();
			if (springArray)
			{
				for (size_t i = 0; i < springArray->getSize(); ++i)
				{
					Entity spEnt = springArray->getEntityAtIdx(i);
					if (isEditorInternal(spEnt))
						continue;
					const auto& sp = springArray->getDataAtIdx(i);
					if (!hasTransform(sp.entityA) || !hasTransform(sp.entityB))
						continue;
					if (!m_tempRegistry->hasComponent<RigidBody2D>(sp.entityA) ||
						!m_tempRegistry->hasComponent<RigidBody2D>(sp.entityB))
						continue;
					m_links.push_back({sp.entityA, sp.entityB, getSimulationId(sp.entityA), getSimulationId(sp.entityB),
									   sp.restDistance, LinkType::Spring, spEnt});
				}
			}

			auto distArray = m_tempRegistry->getComponentArray<DistanceConstraint>();
			if (distArray)
			{
				for (size_t i = 0; i < distArray->getSize(); ++i)
				{
					Entity dcEnt = distArray->getEntityAtIdx(i);
					if (isEditorInternal(dcEnt))
						continue;
					const auto& dc = distArray->getDataAtIdx(i);
					if (!hasTransform(dc.entityA) || !hasTransform(dc.entityB))
						continue;
					if (!m_tempRegistry->hasComponent<RigidBody2D>(dc.entityA) ||
						!m_tempRegistry->hasComponent<RigidBody2D>(dc.entityB))
						continue;
					m_links.push_back({dc.entityA, dc.entityB, getSimulationId(dc.entityA), getSimulationId(dc.entityB),
									   dc.distance, LinkType::Distance, dcEnt});
				}
			}

			auto shapeArray = m_tempRegistry->getComponentArray<Shape>();
			if (shapeArray)
			{
				for (size_t i = 0; i < shapeArray->getSize(); ++i)
				{
					Entity e = shapeArray->getEntityAtIdx(i);
					if (isEditorInternal(e))
						continue;
					m_shapes.push_back(e);
				}
				rebuildShapesOrder();
			}
		}

		void destroyClusterEntities()
		{
			for (DistanceLink& link : m_links)
			{
				m_tempRegistry->destroyEntity(link.constraintEntity);
			}
			m_links.clear();
			m_tempRegistry->freeRemovedComponents();

			for (Entity shapeEnt : m_shapes)
			{
				if (m_tempSvc)
				{
					m_tempSvc->names().removeName(shapeEnt);
					m_tempSvc->tags().removeAllTags(shapeEnt);
				}
				m_tempRegistry->destroyEntity(shapeEnt);
			}
			m_shapes.clear();
			m_selectedShape = INVALID_ENTITY;
			m_shapeNameEntity = INVALID_ENTITY;
			m_bindingPick = {};

			for (const BallInfo& ball : m_balls)
			{
				if (m_tempSvc)
				{
					m_tempSvc->names().removeName(ball.entity);
					m_tempSvc->tags().removeAllTags(ball.entity);
				}
				m_tempRegistry->destroyEntity(ball.entity);
			}
			m_balls.clear();
			m_tempRegistry->freeRemovedComponents();
			m_tempSvc->render().forceShaderRefresh2D();
		}

		void applyUndoState(const ClusterUndoState& state)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}

			m_isRelaxing = false;
			m_relaxationStable = false;
			m_relaxationVelocities.clear();

			m_leftAction = LeftAction::None;
			m_draggedBalls.clear();
			m_draggedShape = INVALID_ENTITY;
			m_draggingBoundShapeHint = false;
			m_boxSelectBaseBalls.clear();
			m_constraintStartBall = static_cast<Entity>(-1);
			m_draggedLinkConstraint = static_cast<Entity>(-1);
			m_uiHoveredLink = static_cast<Entity>(-1);
			m_uiHoveredShape = INVALID_ENTITY;
			m_modifyPressPending = false;
			m_modifyDragActive = false;
			m_modifyPressedLink = static_cast<Entity>(-1);
			m_hasPendingBallDragUndo = false;
			m_resizedLinksDuringBallDrag = false;
			m_hasPendingShapeDragUndo = false;
			m_hasPendingLinkDragUndo = false;
			m_hasUiDragUndo = false;
			m_paintChangedAny = false;
			m_bindingPick = {};
			resetRotateDragState();
			clearAllSelection();

			destroyClusterEntities();

			if (!state.sceneJson.is_null() && state.sceneJson.is_object())
			{
				std::vector<Entity> loadedEntities;
				SceneSerializer::loadFromJson(*this, state.sceneJson, m_currentFilePath, nullptr, false,
											  &loadedEntities);
			}

			rebuildTrackedEntitiesFromRegistry();
			ShapeBindingSystem::update(*m_tempRegistry);
			m_tempSvc->render().forceShaderRefresh2D();

			for (size_t idx : state.selectedLinkIndices)
			{
				if (idx < m_links.size())
				{
					m_selectedLinkConstraints.push_back(m_links[idx].constraintEntity);
				}
			}

			for (size_t idx : state.selectedBallIndices)
			{
				if (idx < m_balls.size())
				{
					m_selectedBalls.push_back(m_balls[idx].entity);
				}
			}
			m_tagBufferEntity = static_cast<Entity>(-1);

			if (state.selectedShapeIndex >= 0 && static_cast<size_t>(state.selectedShapeIndex) < m_shapes.size())
			{
				m_selectedShape = m_shapes[static_cast<size_t>(state.selectedShapeIndex)];
				m_shapeNameEntity = INVALID_ENTITY;
			}
		}

		void applyGravitySettings()
		{
			if (m_isSimulating && m_tempSvc != nullptr)
			{
				m_tempSvc->physics().setGravity(m_gravityEnabled ? m_playGravity : 0.0f);
			}
		}

		void applyLinkDistance(DistanceLink& link)
		{
			if (link.type == LinkType::Distance)
			{
				if (m_tempRegistry->hasComponent<DistanceConstraint>(link.constraintEntity))
				{
					auto& constraint = m_tempRegistry->getComponent<DistanceConstraint>(link.constraintEntity);
					constraint.distance = link.restDistance;
					m_tempRegistry->setComponentDirty(constraint);
				}
			}
			else
			{
				if (m_tempRegistry->hasComponent<Spring>(link.constraintEntity))
				{
					auto& spring = m_tempRegistry->getComponent<Spring>(link.constraintEntity);
					spring.restDistance = link.restDistance;
					m_tempRegistry->setComponentDirty(spring);
				}
			}
		}

		bool resizeLinkToCurrentDistance(DistanceLink& link)
		{
			if (!hasTransform(link.a) || !hasTransform(link.b))
			{
				return false;
			}

			const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
			const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
			const vec2 pa(ta.position.x, ta.position.y);
			const vec2 pb(tb.position.x, tb.position.y);

			// Auto-resize has no upper bound: the link follows wherever the atom was dragged or snapped.
			const float nextDistance = (std::max)(glm::length(pb - pa), minAllowedLinkDistance(link.type));
			if (std::abs(link.restDistance - nextDistance) <= 1e-5f)
			{
				return false;
			}

			link.restDistance = nextDistance;
			applyLinkDistance(link);
			return true;
		}

		void resizeLinksForBall(Entity ball, const std::unordered_set<Entity>* ignoreOtherSet = nullptr)
		{
			bool anyResized = false;
			for (DistanceLink& link : m_links)
			{
				if (link.a == ball || link.b == ball)
				{
					const Entity other = (link.a == ball) ? link.b : link.a;
					if (ignoreOtherSet != nullptr && ignoreOtherSet->count(other) > 0)
					{
						continue;
					}
					anyResized |= resizeLinkToCurrentDistance(link);
				}
			}
			if (anyResized)
			{
				m_syncedLinkDist = -1.0f;
				if (m_leftAction == LeftAction::DragBalls)
				{
					for (const auto& entry : m_draggedBalls)
					{
						if (entry.entity == ball)
						{
							m_resizedLinksDuringBallDrag = true;
							break;
						}
					}
				}
			}
		}

		void removeLinkAt(size_t index)
		{
			if (index >= m_links.size() || m_tempRegistry == nullptr)
			{
				return;
			}

			DistanceLink& link = m_links[index];
			if (m_draggedLinkConstraint == link.constraintEntity)
			{
				m_draggedLinkConstraint = static_cast<Entity>(-1);
				m_hasPendingLinkDragUndo = false;
			}
			if (m_modifyPressedLink == link.constraintEntity)
			{
				m_modifyPressedLink = static_cast<Entity>(-1);
				m_modifyPressPending = false;
				m_modifyDragActive = false;
			}
			if (m_uiHoveredLink == link.constraintEntity)
			{
				m_uiHoveredLink = static_cast<Entity>(-1);
			}
			m_selectedLinkConstraints.erase(
				std::remove(m_selectedLinkConstraints.begin(), m_selectedLinkConstraints.end(), link.constraintEntity),
				m_selectedLinkConstraints.end());

			Entity constraintEnt = link.constraintEntity;

			m_tempRegistry->destroyEntity(constraintEnt);
			m_links.erase(m_links.begin() + static_cast<std::ptrdiff_t>(index));
		}

		void removeBall(Entity e)
		{
			if (!isValidEntityId(e) || m_tempRegistry == nullptr)
			{
				return;
			}

			// 1. Remove all links in m_links connected to this ball
			for (size_t i = 0; i < m_links.size();)
			{
				if (m_links[i].a == e || m_links[i].b == e)
				{
					removeLinkAt(i);
				}
				else
				{
					++i;
				}
			}

			// 2. Sweep registry for any remaining distance constraints or springs referencing this entity
			auto dcArray = m_tempRegistry->getComponentArray<DistanceConstraint>();
			if (dcArray)
			{
				for (size_t i = 0; i < dcArray->getSize(); ++i)
				{
					auto& dc = dcArray->getDataAtIdx(i);
					if (dc.entityA == e || dc.entityB == e)
					{
						Entity dcEnt = dcArray->getEntityAtIdx(i);
						m_tempRegistry->destroyEntity(dcEnt);
					}
				}
			}

			auto springArray = m_tempRegistry->getComponentArray<Spring>();
			if (springArray)
			{
				for (size_t i = 0; i < springArray->getSize(); ++i)
				{
					auto& sp = springArray->getDataAtIdx(i);
					if (sp.entityA == e || sp.entityB == e)
					{
						Entity spEnt = springArray->getEntityAtIdx(i);
						m_tempRegistry->destroyEntity(spEnt);
					}
				}
			}

			// Process constraint removals in ECS and physics simulation while the ball still exists
			m_tempRegistry->freeRemovedComponents();

			// Clear any shape parameter bindings pointing at this ball so recycled entity IDs cannot hijack them
			ShapeBindingSystem::clearReferencesToEntity(*m_tempRegistry, e);
			if (m_bindingPick.presetEntityA == e)
			{
				m_bindingPick.presetEntityA = INVALID_ENTITY;
			}

			// 3. Remove name and tags
			if (m_tempSvc)
			{
				m_tempSvc->names().removeName(e);
				m_tempSvc->tags().removeAllTags(e);
			}

			// 4. Remove from m_balls
			m_balls.erase(
				std::remove_if(m_balls.begin(), m_balls.end(), [e](const BallInfo& b) { return b.entity == e; }),
				m_balls.end());

			// 5. Clean up state references
			m_draggedBalls.erase(std::remove_if(m_draggedBalls.begin(), m_draggedBalls.end(),
												[e](const DraggedBallEntry& d) { return d.entity == e; }),
								 m_draggedBalls.end());
			if (m_leftAction == LeftAction::DragBalls && m_draggedBalls.empty())
			{
				m_leftAction = LeftAction::None;
				m_hasPendingBallDragUndo = false;
				m_resizedLinksDuringBallDrag = false;
			}
			if (m_constraintStartBall == e)
			{
				m_constraintStartBall = static_cast<Entity>(-1);
			}
			m_selectedBalls.erase(std::remove(m_selectedBalls.begin(), m_selectedBalls.end(), e),
								  m_selectedBalls.end());
			if (m_tagBufferEntity == e)
			{
				m_tagBufferEntity = static_cast<Entity>(-1);
			}
			m_relaxationVelocities.erase(e);

			// 6. Destroy ball entity in registry and flush deferred ECS removals
			m_tempRegistry->destroyEntity(e);
			m_tempRegistry->freeRemovedComponents();

			// 7. Refresh simulation IDs in m_balls and m_links (due to particle swap in Simulation2D)
			refreshSimulationIds();
		}

		// -----------------------------------------------------------------------
		// Scene files
		// -----------------------------------------------------------------------

		void clearCluster()
		{
			if (m_isSimulating)
			{
				m_hasPlaySnapshot = false;
				setSimulation(false);
			}
			m_hasPlaySnapshot = false;
			m_hasManualSnapshot = false;

			destroyClusterEntities();

			m_leftAction = LeftAction::None;
			m_draggedBalls.clear();
			m_draggedShape = INVALID_ENTITY;
			m_draggingBoundShapeHint = false;
			m_boxSelectBaseBalls.clear();
			m_draggedLinkConstraint = static_cast<Entity>(-1);
			m_constraintStartBall = static_cast<Entity>(-1);
			m_uiHoveredLink = static_cast<Entity>(-1);
			m_uiHoveredShape = INVALID_ENTITY;
			m_modifyPressPending = false;
			m_modifyDragActive = false;
			m_modifyPressedLink = static_cast<Entity>(-1);
			m_hasPendingBallDragUndo = false;
			m_resizedLinksDuringBallDrag = false;
			m_hasPendingShapeDragUndo = false;
			m_hasPendingLinkDragUndo = false;
			m_hasUiDragUndo = false;
			m_paintChangedAny = false;
			resetRotateDragState();
			m_rightWasDown = false;
			m_rightDidDrag = false;
			clearAllSelection();
			m_currentFilePath.clear();
			std::snprintf(m_fileNameBuf, sizeof(m_fileNameBuf), "cluster");
			m_isRelaxing = false;
			m_relaxationStable = false;
			m_relaxationVelocities.clear();
		}

		bool isClusterDirty() const
		{
			return m_undoHistory.isDirty();
		}

		void markClusterClean()
		{
			m_undoHistory.markClean();
		}

		void confirmIfDirty(std::function<void()> action)
		{
			std::string docName = !m_currentFilePath.empty()
									  ? std::filesystem::path(m_currentFilePath).filename().string()
									  : currentFileName();
			m_unsavedPrompt.request(isClusterDirty(), std::move(docName), std::move(action));
		}

		void confirmLeaveCluster(std::function<void()> proceed)
		{
			confirmIfDirty(
				[this, proceed = std::move(proceed)]()
				{
					if (m_isSimulating)
					{
						setSimulation(false);
					}
					if (proceed)
					{
						proceed();
					}
				});
		}

		void saveBeforeProceed(std::function<void()> proceed)
		{
			m_unsavedPrompt.saveAndThen(
				isClusterDirty(),
				[this]() -> bool
				{
					if (m_isSimulating)
					{
						setSimulation(false);
					}
					if (!m_currentFilePath.empty())
					{
						saveClusterTo(m_currentFilePath);
						return !isClusterDirty();
					}
					openSaveFileDialog();
					return false;
				},
				std::move(proceed));
		}

		void requestNewCluster()
		{
			confirmIfDirty(
				[this]()
				{
					clearCluster();
					clearUndoHistory();
					markClusterClean();
				});
		}

		void requestOpenLoadFileDialog()
		{
			confirmIfDirty([this]() { openLoadFileDialog(); });
		}

		void requestLoadCluster(const std::string& path, bool addToRecent = true)
		{
			confirmIfDirty([this, path, addToRecent]() { loadCluster(path, addToRecent); });
		}

		void renderUnsavedChangesModal()
		{
			m_unsavedPrompt.render(
				[this]() -> bool
				{
					if (m_isSimulating)
					{
						setSimulation(false);
					}
					if (!m_currentFilePath.empty())
					{
						saveClusterTo(m_currentFilePath);
						return !isClusterDirty();
					}
					openSaveFileDialog();
					return false;
				},
				[this]()
				{
					if (m_isSimulating)
					{
						setSimulation(false);
					}
					markClusterClean();
				});
		}

		void saveCluster()
		{
			if (m_isSimulating)
			{
				setSimulation(false);
			}

			if (m_currentFilePath.empty())
			{
				openSaveFileDialog();
				return;
			}
			saveClusterTo(m_currentFilePath);
		}

		void saveClusterTo(const std::string& path)
		{
			if (m_isSimulating)
			{
				setSimulation(false);
			}

			std::string finalPath = path;
			if (!finalPath.ends_with(".weirdcluster"))
			{
				finalPath += ".weirdcluster";
			}

			m_tempSvc->serialization().saveScene(finalPath);
			const bool sameSuppressedFile = (m_suppressRecentForCurrentFile && finalPath == m_currentFilePath);
			m_currentFilePath = finalPath;
			if (!sameSuppressedFile)
			{
				m_suppressRecentForCurrentFile = false;
				ToolsSession::getInstance().addRecentCluster(finalPath);
			}
			markClusterClean();
			WeirdEngine::Logger::log("Saved cluster to " + finalPath);
		}

		std::string getDefaultDialogDirectory() const
		{
			const std::string& projectRoot = ToolsSession::getInstance().getActiveProjectRoot();
			if (projectRoot.empty())
			{
				return {};
			}
			std::filesystem::path assetsDir = std::filesystem::path(projectRoot) / "assets";
			std::error_code ec;
			if (std::filesystem::exists(assetsDir, ec) && std::filesystem::is_directory(assetsDir, ec))
			{
				return assetsDir.string();
			}
			if (std::filesystem::exists(projectRoot, ec) && std::filesystem::is_directory(projectRoot, ec))
			{
				return projectRoot;
			}
			return {};
		}

		void openLoadFileDialog()
		{
#ifdef __EMSCRIPTEN__
			loadClusterFromName();
#else
			static SDL_DialogFileFilter filters[1] = {{"Weird Cluster (*.weirdcluster)", "weirdcluster"}};
			std::string defaultLoc = getDefaultDialogDirectory();
			SDL_ShowOpenFileDialog(onOpenFileCallback, this, nullptr, filters, 1,
								   defaultLoc.empty() ? nullptr : defaultLoc.c_str(), false);
#endif
		}

		void openSaveFileDialog()
		{
#ifdef __EMSCRIPTEN__
			saveClusterFromName();
#else
			static SDL_DialogFileFilter filters[1] = {{"Weird Cluster (*.weirdcluster)", "weirdcluster"}};
			std::string defaultLoc = currentFileName();
			std::string defaultDir = getDefaultDialogDirectory();
			if (!defaultDir.empty())
			{
				defaultLoc = (std::filesystem::path(defaultDir) / defaultLoc).string();
			}
			SDL_ShowSaveFileDialog(onSaveFileCallback, this, nullptr, filters, 1, defaultLoc.c_str());
#endif
		}

		void openCustomShapeDialog()
		{
#ifndef __EMSCRIPTEN__
			static SDL_DialogFileFilter filters[1] = {{ "Weird Shape (*.weirdshape)", "weirdshape" }};
			std::string defaultLoc = getDefaultDialogDirectory();
			SDL_ShowOpenFileDialog(onOpenCustomShapeCallback, this, nullptr, filters, 1,
								   defaultLoc.empty() ? nullptr : defaultLoc.c_str(), false);
#endif
		}

		void pollFileActions()
		{
			std::string loadPath;
			std::string savePath;
			std::string customShapePath;
			bool saveCancelled = false;
			{
				std::lock_guard<std::mutex> lock(m_fileMutex);
				loadPath = std::exchange(m_pendingLoadPath, {});
				savePath = std::exchange(m_pendingSavePath, {});
				customShapePath = std::exchange(m_pendingCustomShapePath, {});
				saveCancelled = std::exchange(m_pendingSaveCancelled, false);
			}

			if (!loadPath.empty())
			{
				loadCluster(loadPath, true);
				m_currentFilePath = loadPath;
			}

			if (!customShapePath.empty())
			{
				const Entity created =
					addCustomShape(customShapePath, m_hasPendingCustomShapePos ? &m_pendingCustomShapePos : nullptr);
				m_hasPendingCustomShapePos = false;
				if (isValidEntityId(created) && m_activeSideTab != SideTab::Inspector &&
					m_activeSideTab != SideTab::Shapes)
				{
					requestSideTab(SideTab::Inspector);
				}
			}

			if (!savePath.empty())
			{
				saveClusterTo(savePath);
				m_unsavedPrompt.notifySaveFinished(!isClusterDirty());
			}
			else if (saveCancelled)
			{
				m_unsavedPrompt.notifySaveFinished(false);
			}
		}

#ifndef __EMSCRIPTEN__
		static void SDLCALL onOpenCustomShapeCallback(void* userdata, const char* const* filelist, int filter)
		{
			(void)filter;
			auto* editor = static_cast<ClusterEditor*>(userdata);
			if (!filelist || !*filelist)
			{
				return;
			}

			std::lock_guard<std::mutex> liveLock(s_liveClusterMutex);
			if (!isLiveEditor(editor))
			{
				return;
			}
			std::lock_guard<std::mutex> lock(editor->m_fileMutex);
			editor->m_pendingCustomShapePath = *filelist;
		}

		static void SDLCALL onOpenFileCallback(void* userdata, const char* const* filelist, int filter)
		{
			(void)filter;
			auto* editor = static_cast<ClusterEditor*>(userdata);
			if (!filelist || !*filelist)
			{
				return;
			}

			std::lock_guard<std::mutex> liveLock(s_liveClusterMutex);
			if (!isLiveEditor(editor))
			{
				return;
			}
			std::lock_guard<std::mutex> lock(editor->m_fileMutex);
			editor->m_pendingLoadPath = *filelist;
		}

		static void SDLCALL onSaveFileCallback(void* userdata, const char* const* filelist, int filter)
		{
			(void)filter;
			auto* editor = static_cast<ClusterEditor*>(userdata);
			if (!editor)
			{
				return;
			}

			std::lock_guard<std::mutex> liveLock(s_liveClusterMutex);
			if (!isLiveEditor(editor))
			{
				return;
			}
			std::lock_guard<std::mutex> lock(editor->m_fileMutex);
			if (!filelist || !*filelist)
			{
				editor->m_pendingSaveCancelled = true;
				return;
			}
			editor->m_pendingSavePath = *filelist;
			editor->m_pendingSaveCancelled = false;
		}
#endif

		std::string currentFileName() const
		{
			std::string fileName(m_fileNameBuf);
			if (fileName.empty())
			{
				fileName = "cluster";
			}
			if (!fileName.ends_with(".weirdcluster"))
			{
				fileName += ".weirdcluster";
			}
			return fileName;
		}

		void saveClusterFromName()
		{
			saveClusterTo(m_tempSvc->resources().assetPath("Organisms/") + currentFileName());
		}

		void loadClusterFromName()
		{
			// Only used by the Emscripten file fallback; keep it referenced everywhere
			// to avoid dead-code surprises when building for the web.
			const std::string path = m_tempSvc->resources().assetPath("Organisms/") + currentFileName();
			loadCluster(path);
			m_currentFilePath = path;
		}

		void removeFallenBalls()
		{
			if (m_isSimulating)
			{
				return;
			}

			std::vector<Entity> toDelete;
			toDelete.reserve(m_balls.size());

			for (const auto& b : m_balls)
			{
				if (!hasTransform(b.entity))
				{
					toDelete.push_back(b.entity);
					continue;
				}

				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				if (t.position.y < -1000.0f)
				{
					toDelete.push_back(b.entity);
				}
			}

			if (toDelete.empty())
			{
				return;
			}

			for (Entity e : toDelete)
			{
				removeBall(e);
			}
		}

		void spawnBallAt(vec2 worldPos)
		{
			pushUndoState();

			const vec2 world = computeNonOverlappingPlacement(worldPos, worldPos, static_cast<Entity>(-1));
			createBallEntity(world, static_cast<unsigned int>(m_selectedMaterial), false);
		}

		void spawnBallAtMouse()
		{
			spawnBallAt(getMouseWorldPosition());
		}

		vec2 getMouseWorldPosition()
		{
			auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			return ECS::Camera::screenPositionToWorldPosition2D(
				cam, vec2(m_tempSvc->input().getMouseX(), m_tempSvc->input().getMouseY()));
		}

		bool gridEnabled() const
		{
			return m_grid != GridMode::Off;
		}

		vec2 snapToGrid(vec2 pos, Entity exclude = static_cast<Entity>(-1))
		{
			if (m_grid == GridMode::Hex)
			{
				return snapToHexGrid(pos, exclude);
			}
			return snapToSquareGrid(pos, exclude);
		}

		vec2 snapToSquareGrid(vec2 pos, Entity exclude)
		{
			vec2 nearest(std::round(pos.x / GRID_CELL) * GRID_CELL, std::round(pos.y / GRID_CELL) * GRID_CELL);

			if (!isCellOccupied(nearest, exclude))
				return nearest;

			// Spiral outward to find the closest free cell.
			for (int radius = 1; radius <= 50; ++radius)
			{
				float bestDist = (std::numeric_limits<float>::max)();
				vec2 bestCell = nearest;
				bool found = false;

				for (int dx = -radius; dx <= radius; ++dx)
				{
					for (int dy = -radius; dy <= radius; ++dy)
					{
						if (std::abs(dx) != radius && std::abs(dy) != radius)
							continue; // only check the outer ring

						vec2 candidate(nearest.x + dx * GRID_CELL, nearest.y + dy * GRID_CELL);

						if (isCellOccupied(candidate, exclude))
							continue;

						float d = glm::length(candidate - pos);
						if (d < bestDist)
						{
							bestDist = d;
							bestCell = candidate;
							found = true;
						}
					}
				}

				if (found)
					return bestCell;
			}

			return nearest; // fallback
		}

		// Hex grid centers use an odd-r offset layout: rows are spaced by
		// sqrt(3)/2 cells and every other row is offset by half a cell.
		vec2 hexCellCenter(int col, int row) const
		{
			const float offset = ((row & 1) != 0) ? GRID_CELL * 0.5f : 0.0f;
			return vec2(col * GRID_CELL + offset, row * HEX_ROW_HEIGHT);
		}

		vec2 nearestHexCellCenter(vec2 pos) const
		{
			const int baseRow = static_cast<int>(std::round(pos.y / HEX_ROW_HEIGHT));
			vec2 best = hexCellCenter(0, 0);
			float bestDist = (std::numeric_limits<float>::max)();

			for (int row = baseRow - 1; row <= baseRow + 1; ++row)
			{
				const float offset = ((row & 1) != 0) ? GRID_CELL * 0.5f : 0.0f;
				const int col = static_cast<int>(std::round((pos.x - offset) / GRID_CELL));
				const vec2 center = hexCellCenter(col, row);
				const float d = glm::length2(center - pos);
				if (d < bestDist)
				{
					bestDist = d;
					best = center;
				}
			}

			return best;
		}

		vec2 snapToHexGrid(vec2 pos, Entity exclude)
		{
			const vec2 nearest = nearestHexCellCenter(pos);
			if (!isCellOccupied(nearest, exclude))
				return nearest;

			// Spiral through hex rings in axial coordinates to find the closest free cell.
			const int centerRow = static_cast<int>(std::round(nearest.y / HEX_ROW_HEIGHT));
			const int centerCol = static_cast<int>(std::round(nearest.x / GRID_CELL));
			const int centerQ = centerCol - (centerRow - (centerRow & 1)) / 2;
			const int centerR = centerRow;

			for (int radius = 1; radius <= 50; ++radius)
			{
				float bestDist = (std::numeric_limits<float>::max)();
				vec2 bestCell = nearest;
				bool found = false;

				for (int q = centerQ - radius; q <= centerQ + radius; ++q)
				{
					for (int r = centerR - radius; r <= centerR + radius; ++r)
					{
						const int dq = q - centerQ;
						const int dr = r - centerR;
						if ((std::max)({std::abs(dq), std::abs(dr), std::abs(dq + dr)}) != radius)
							continue; // only check the outer ring

						const int col = q + (r - (r & 1)) / 2;
						const vec2 candidate = hexCellCenter(col, r);

						if (isCellOccupied(candidate, exclude))
							continue;

						const float d = glm::length(candidate - pos);
						if (d < bestDist)
						{
							bestDist = d;
							bestCell = candidate;
							found = true;
						}
					}
				}

				if (found)
					return bestCell;
			}

			return nearest; // fallback
		}

		bool isCellOccupied(vec2 cell, Entity exclude) const
		{
			constexpr float MIN_SEP_SQ = (BALL_DIAMETER - 0.02f) * (BALL_DIAMETER - 0.02f);
			for (const auto& b : m_balls)
			{
				if (b.entity == exclude || !hasTransform(b.entity))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				const vec2 p(t.position.x, t.position.y);
				if (glm::length2(p - cell) < MIN_SEP_SQ)
				{
					return true;
				}
			}
			return false;
		}

		float minBallDistanceSqToOthers(vec2 pos, Entity excludeBall) const
		{
			float minSq = (std::numeric_limits<float>::max)();
			for (const auto& b : m_balls)
			{
				if (b.entity == excludeBall || !hasTransform(b.entity))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				const vec2 other(t.position.x, t.position.y);
				minSq = (std::min)(minSq, glm::length2(pos - other));
			}
			return minSq;
		}

		vec2 projectOutOfBalls(vec2 pos, vec2 fallbackFrom, Entity excludeBall, int sweeps = 12) const
		{
			constexpr float MIN_DIST_SQ = BALL_DIAMETER * BALL_DIAMETER;
			for (int s = 0; s < sweeps; ++s)
			{
				bool anyPushed = false;
				for (size_t i = 0; i < m_balls.size(); ++i)
				{
					const Entity otherEnt = m_balls[i].entity;
					if (otherEnt == excludeBall || !hasTransform(otherEnt))
					{
						continue;
					}
					const auto& t = m_tempRegistry->getComponent<Transform>(otherEnt);
					const vec2 other(t.position.x, t.position.y);
					const vec2 diff = pos - other;
					const float distSq = glm::length2(diff);
					if (distSq >= MIN_DIST_SQ - 1e-6f)
					{
						continue;
					}
					anyPushed = true;

					vec2 dir(1.0f, 0.0f);
					if (distSq >= 1e-8f)
					{
						dir = diff / std::sqrt(distSq);
					}
					else
					{
						const vec2 fbDiff = fallbackFrom - other;
						const float fbLenSq = glm::length2(fbDiff);
						if (fbLenSq >= 1e-8f)
						{
							dir = fbDiff / std::sqrt(fbLenSq);
						}
						else
						{
							const float angle = static_cast<float>(i) * 2.3999632f;
							dir = vec2(std::cos(angle), std::sin(angle));
						}
					}
					pos = other + dir * BALL_DIAMETER;
				}
				if (!anyPushed)
				{
					break;
				}
			}
			return pos;
		}

		vec2 resolveBallDragNonOverlap(vec2 candidate, vec2 fallbackFrom, Entity excludeBall) const
		{
			constexpr float VALID_DIST_SQ = (BALL_DIAMETER - 2e-3f) * (BALL_DIAMETER - 2e-3f);
			if (m_balls.empty())
			{
				return candidate;
			}

			const vec2 projected = projectOutOfBalls(candidate, fallbackFrom, excludeBall);
			if (minBallDistanceSqToOthers(projected, excludeBall) >= VALID_DIST_SQ)
			{
				return projected;
			}

			// Candidate landed inside a tight pocket; bisect along the move segment so surface sliding stops cleanly.
			if (minBallDistanceSqToOthers(fallbackFrom, excludeBall) >= VALID_DIST_SQ)
			{
				vec2 best = fallbackFrom;
				float lo = 0.0f;
				float hi = 1.0f;
				for (int step = 0; step < 5; ++step)
				{
					const float mid = 0.5f * (lo + hi);
					const vec2 midProj = projectOutOfBalls(glm::mix(fallbackFrom, candidate, mid), best, excludeBall);
					if (minBallDistanceSqToOthers(midProj, excludeBall) >= VALID_DIST_SQ)
					{
						best = midProj;
						lo = mid;
					}
					else
					{
						hi = mid;
					}
				}
				return best;
			}

			// Previously overlapped ball: keep whichever projection creates more clearance.
			const vec2 fallbackProj = projectOutOfBalls(fallbackFrom, fallbackFrom, excludeBall);
			return (minBallDistanceSqToOthers(projected, excludeBall) >=
					minBallDistanceSqToOthers(fallbackProj, excludeBall))
					   ? projected
					   : fallbackProj;
		}

		vec2 computeNonOverlappingPlacement(vec2 worldPos, vec2 fallbackFrom, Entity excludeBall)
		{
			if (gridEnabled())
			{
				const vec2 snapped = snapToGrid(worldPos, excludeBall);
				if (!isCellOccupied(snapped, excludeBall))
				{
					return snapped;
				}
				return resolveBallDragNonOverlap(snapped, fallbackFrom, excludeBall);
			}
			return resolveBallDragNonOverlap(worldPos, fallbackFrom, excludeBall);
		}

		bool isMouseInViewport() const
		{
			if (m_tempSvc == nullptr || ImGui::GetIO().WantCaptureMouse)
			{
				return false;
			}

			const float winH = static_cast<float>((std::max)(1, Display::height));
			const float mx = m_tempSvc->input().getMouseX();
			const float myTopLeft = winH - m_tempSvc->input().getMouseY();
			return mx >= 0.0f && mx < viewportWidth() && myTopLeft >= viewportTop() && myTopLeft < viewportBottom();
		}

		void togglePinSelectedOrHovered()
		{
			if (m_tempRegistry == nullptr)
			{
				return;
			}

			if (m_leftAction == LeftAction::DragBalls && !m_draggedBalls.empty())
			{
				bool allPinned = true;
				for (const auto& entry : m_draggedBalls)
				{
					if (!entry.keepFixed)
					{
						allPinned = false;
						break;
					}
				}
				const bool nextPin = !allPinned;
				for (auto& entry : m_draggedBalls)
				{
					entry.keepFixed = nextPin;
				}
				return;
			}

			if (!m_selectedBalls.empty())
			{
				bool allPinned = true;
				for (Entity e : m_selectedBalls)
				{
					if (m_tempRegistry->hasComponent<RigidBody2D>(e) &&
						!m_tempRegistry->getComponent<RigidBody2D>(e).isFixed)
					{
						allPinned = false;
						break;
					}
				}
				const bool nextPin = !allPinned;
				pushUndoState();
				for (Entity e : m_selectedBalls)
				{
					if (m_tempRegistry->hasComponent<RigidBody2D>(e))
					{
						auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
						rb.isFixed = nextPin;
						m_tempRegistry->setComponentDirty(rb);
					}
				}
				return;
			}

			Entity target = isMouseInViewport() ? pickBallAtMouse() : static_cast<Entity>(-1);
			if (!isValidEntityId(target) || !m_tempRegistry->hasComponent<RigidBody2D>(target))
			{
				return;
			}
			pushUndoState();
			auto& rb = m_tempRegistry->getComponent<RigidBody2D>(target);
			rb.isFixed = !rb.isFixed;
			m_tempRegistry->setComponentDirty(rb);
		}

		void handleCameraInput()
		{
			const bool inViewport = isMouseInViewport();
			if (inViewport)
			{
				float wheel = 0.0f;
				if (m_tempSvc->input().getMouseButtonDown(Input::WheelUp))
					wheel += 1.0f;
				if (m_tempSvc->input().getMouseButtonDown(Input::WheelDown))
					wheel -= 1.0f;
				if (wheel != 0.0f)
					zoomCamera(wheel);
			}

			const bool middleDown = m_tempSvc->input().getMouseButton(Input::MiddleClick);
			if (middleDown && m_middleWasDown)
			{
				panCamera(vec2(m_tempSvc->input().getMouseDeltaXRaw(), -m_tempSvc->input().getMouseDeltaYRaw()));
			}
			m_middleWasDown = middleDown && (m_middleWasDown || inViewport);
		}

		void zoomCamera(float steps)
		{
			auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());

			const float oldDistance = cam.position.z;
			const float newDistance = (std::clamp)(oldDistance * std::pow(1.0f - CAMERA_ZOOM_STEP, steps),
												   CAMERA_MIN_DISTANCE, CAMERA_MAX_DISTANCE);
			if (std::abs(newDistance - oldDistance) < 0.0001f)
				return;

			const vec2 mouse(m_tempSvc->input().getMouseX(), m_tempSvc->input().getMouseY());
			const vec2 world = ECS::Camera::screenPositionToWorldPosition2D(cam, mouse);
			const float halfWidth = (std::max)(1.0f, static_cast<float>(Display::width) * 0.5f);
			const float halfHeight = (std::max)(1.0f, static_cast<float>(Display::height) * 0.5f);
			const float scale = newDistance / halfHeight;

			cam.position.z = newDistance;
			cam.position.x = world.x - (mouse.x - halfWidth) * scale;
			cam.position.y = world.y - (mouse.y - halfHeight) * scale;
			m_tempRegistry->setComponentDirty(cam);
			m_cameraPosition = cam.position;
		}

		void panCamera(vec2 screenDelta)
		{
			auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const float halfHeight = (std::max)(1.0f, static_cast<float>(Display::height) * 0.5f);
			const float scale = cam.position.z / halfHeight;

			cam.position.x -= screenDelta.x * scale;
			cam.position.y -= screenDelta.y * scale;
			m_tempRegistry->setComponentDirty(cam);
			m_cameraPosition = cam.position;
		}

		void handleRightMouseInput()
		{
			const bool rightDown = m_tempSvc->input().getMouseButton(Input::RightClick);
			const vec2 mousePx(m_tempSvc->input().getMouseX(), m_tempSvc->input().getMouseY());

			if (rightDown && !m_rightWasDown)
			{
				if (isMouseInViewport())
				{
					m_rightWasDown = true;
					m_rightDidDrag = false;
					m_rightPressMousePx = mousePx;
					m_rightPressWorldPos = getMouseWorldPosition();
				}
				return;
			}

			if (rightDown && m_rightWasDown)
			{
				if (glm::length(mousePx - m_rightPressMousePx) > 3.5f)
				{
					m_rightDidDrag = true;
				}
				if (!m_middleWasDown)
				{
					panCamera(vec2(m_tempSvc->input().getMouseDeltaXRaw(), -m_tempSvc->input().getMouseDeltaYRaw()));
				}
				return;
			}

			if (!rightDown && m_rightWasDown)
			{
				if (!m_rightDidDrag)
				{
					if (m_bindingPick.active)
					{
						m_bindingPick = {};
					}
					else if (isValidEntityId(m_constraintStartBall))
					{
						m_constraintStartBall = static_cast<Entity>(-1);
					}
					else
					{
						m_contextMenuWorldPos = m_rightPressWorldPos;
						m_openViewportContextMenu = true;
					}
				}
				m_rightWasDown = false;
				m_rightDidDrag = false;
			}
		}

		void handleLeftMouseInput()
		{
			const bool freshClick = m_tempSvc->input().getMouseButtonDown(Input::LeftClick) &&
									!m_tempSvc->input().isUIClick() && isMouseInViewport();
			const bool leftHeld = m_tempSvc->input().getMouseButton(Input::LeftClick);
			const bool leftReleased = m_tempSvc->input().getMouseButtonUp(Input::LeftClick);
			const vec2 mouseWorld = getMouseWorldPosition();

			if (freshClick && m_bindingPick.active)
			{
				handleBindingPickClick();
				return;
			}

			if (m_toolMode == ToolMode::Add)
			{
				if (freshClick)
				{
					spawnBallAtMouse();
				}
				return;
			}

			if (m_toolMode == ToolMode::Spring || m_toolMode == ToolMode::Distance)
			{
				if (freshClick)
				{
					handleConstraintClick();
				}
				else if (leftReleased && isValidEntityId(m_constraintStartBall) && !m_tempSvc->input().isUIClick() &&
						 isMouseInViewport())
				{
					const Entity hit = pickBallAtMouse();
					if (isValidEntityId(hit) && hit != m_constraintStartBall)
					{
						const LinkType type =
							(m_toolMode == ToolMode::Distance) ? LinkType::Distance : LinkType::Spring;
						addConstraintLink(m_constraintStartBall, hit, type);
						m_constraintStartBall = static_cast<Entity>(-1);
					}
				}
				return;
			}

			if (m_toolMode == ToolMode::Paint)
			{
				if (freshClick)
				{
					m_leftAction = LeftAction::PaintStroke;
					m_pendingPaintUndo = captureUndoState();
					m_paintChangedAny = false;
					paintBallAtMouseNoUndo();
				}
				else if (m_leftAction == LeftAction::PaintStroke && leftHeld)
				{
					if (isMouseInViewport())
					{
						paintBallAtMouseNoUndo();
					}
				}
				else if (m_leftAction == LeftAction::PaintStroke && !leftHeld)
				{
					if (m_paintChangedAny)
					{
						commitUndoState(m_pendingPaintUndo);
					}
					m_paintChangedAny = false;
					m_leftAction = LeftAction::None;
				}
				return;
			}

			// ToolMode::Select
			if (freshClick)
			{
				Entity hitBall = INVALID_ENTITY;
				int hitLinkIdx = -1;
				Entity hitShape = INVALID_ENTITY;
				pickViewportTarget(hitBall, hitLinkIdx, hitShape);

				if (isValidEntityId(hitBall))
				{
					if (isShiftHeld())
					{
						toggleBallSelection(hitBall);
					}
					else
					{
						if (!isBallSelected(hitBall))
						{
							selectSingleBall(hitBall);
						}
						m_leftAction = LeftAction::DragBalls;
						m_dragHasMoved = false;
						m_resizedLinksDuringBallDrag = false;
						m_dragStartMouseWorld = mouseWorld;
						m_pendingBallDragUndo = captureUndoState();
						m_hasPendingBallDragUndo = true;
						m_draggedBalls.clear();
						m_draggedBalls.reserve(m_selectedBalls.size());
						for (Entity e : m_selectedBalls)
						{
							if (!hasTransform(e) || !m_tempRegistry->hasComponent<RigidBody2D>(e))
							{
								continue;
							}
							const auto& t = m_tempRegistry->getComponent<Transform>(e);
							const auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
							m_draggedBalls.push_back({e, vec2(t.position.x, t.position.y), rb.isFixed, rb.isFixed});
						}
						if (m_draggedBalls.size() == 1)
						{
							m_dragPrimaryOffset = m_draggedBalls[0].startPos - mouseWorld;
						}
						else
						{
							m_dragPrimaryOffset = vec2(0.0f);
						}
					}
					if (m_activeSideTab != SideTab::Inspector)
					{
						requestSideTab(SideTab::Inspector);
					}
				}
				else if (hitLinkIdx >= 0 && hitLinkIdx < static_cast<int>(m_links.size()))
				{
					DistanceLink& picked = m_links[static_cast<size_t>(hitLinkIdx)];
					m_leftAction = LeftAction::DragLink;
					m_modifyPressPending = true;
					m_modifyDragActive = false;
					m_modifyPressMouseX = m_tempSvc->input().getMouseX();
					m_modifyPressMouseY = m_tempSvc->input().getMouseY();
					m_pendingLinkDragUndo = captureUndoState();
					m_hasPendingLinkDragUndo = true;
					m_modifyPressedLink = picked.constraintEntity;
					m_linkDragStartX = m_modifyPressMouseX;
					m_linkDragStartDist = picked.restDistance;
				}
				else if (isValidEntityId(hitShape))
				{
					selectShape(hitShape);
					if (m_activeSideTab != SideTab::Inspector && m_activeSideTab != SideTab::Shapes)
					{
						requestSideTab(SideTab::Inspector);
					}
					const bool hasBindings = m_tempRegistry->hasComponent<ShapeParamBindings>(hitShape) &&
											 m_tempRegistry->getComponent<ShapeParamBindings>(hitShape).hasAnyBinding();
					m_leftAction = LeftAction::DragShape;
					m_draggedShape = hitShape;
					m_dragStartMouseWorld = mouseWorld;
					m_dragHasMoved = false;
					m_draggingBoundShapeHint = hasBindings;
					m_hasPendingShapeDragUndo = false;
					if (!hasBindings && m_tempRegistry->hasComponent<Shape>(hitShape))
					{
						const auto& s = m_tempRegistry->getComponent<Shape>(hitShape);
						std::copy(std::begin(s.parameters), std::end(s.parameters), std::begin(m_dragShapeStartParams));
						m_pendingShapeDragUndo = captureUndoState();
						m_hasPendingShapeDragUndo = true;
					}
				}
				else
				{
					m_leftAction = LeftAction::BoxSelect;
					m_boxSelectStartWorld = mouseWorld;
					m_boxSelectCurrentWorld = mouseWorld;
					if (isShiftHeld())
					{
						m_boxSelectBaseBalls = m_selectedBalls;
					}
					else
					{
						m_boxSelectBaseBalls.clear();
						clearAllSelection();
					}
				}
				return;
			}

			if (m_leftAction == LeftAction::DragBalls)
			{
				if (leftHeld)
				{
					const float moveDist = glm::length(mouseWorld - m_dragStartMouseWorld);
					if (!m_dragHasMoved && moveDist >= worldPerPixel() * 2.0f)
					{
						m_dragHasMoved = true;
						if (m_isRelaxing)
						{
							m_isRelaxing = false;
							m_relaxationVelocities.clear();
						}
						for (const auto& entry : m_draggedBalls)
						{
							if (m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
							{
								auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
								rb.isFixed = true;
								m_tempRegistry->setComponentDirty(rb);
							}
						}
					}

					if (m_dragHasMoved && !m_draggedBalls.empty())
					{
						if (m_draggedBalls.size() == 1)
						{
							const Entity ent = m_draggedBalls[0].entity;
							if (hasTransform(ent))
							{
								auto& t = m_tempRegistry->getComponent<Transform>(ent);
								const vec2 prev(t.position.x, t.position.y);
								const vec2 next =
									computeNonOverlappingPlacement(mouseWorld + m_dragPrimaryOffset, prev, ent);
								t.position = vec3(next.x, next.y, 0.0f);
								m_tempRegistry->setComponentDirty(t);
								if (isCtrlHeld() || (gridEnabled() && glm::length2(next - prev) > 0.0f))
								{
									resizeLinksForBall(ent);
								}
							}
						}
						else
						{
							vec2 delta = mouseWorld - m_dragStartMouseWorld;
							if (gridEnabled())
							{
								const vec2 anchor = m_draggedBalls[0].startPos + delta;
								if (m_grid == GridMode::Hex)
								{
									delta = nearestHexCellCenter(anchor) - m_draggedBalls[0].startPos;
								}
								else
								{
									const vec2 snapped(std::round(anchor.x / GRID_CELL) * GRID_CELL,
													   std::round(anchor.y / GRID_CELL) * GRID_CELL);
									delta = snapped - m_draggedBalls[0].startPos;
								}
							}
							std::unordered_set<Entity> draggedSet;
							if (isCtrlHeld() || gridEnabled())
							{
								draggedSet.reserve(m_draggedBalls.size());
								for (const auto& entry : m_draggedBalls)
								{
									draggedSet.insert(entry.entity);
								}
							}
							for (const auto& entry : m_draggedBalls)
							{
								if (hasTransform(entry.entity))
								{
									auto& t = m_tempRegistry->getComponent<Transform>(entry.entity);
									t.position = vec3(entry.startPos.x + delta.x, entry.startPos.y + delta.y, 0.0f);
									m_tempRegistry->setComponentDirty(t);
								}
								if (m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
								{
									auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
									rb.velocity = vec2(0.0f);
									m_tempRegistry->setComponentDirty(rb);
								}
							}
							if (!draggedSet.empty())
							{
								for (const auto& entry : m_draggedBalls)
								{
									resizeLinksForBall(entry.entity, &draggedSet);
								}
							}
						}
						ShapeBindingSystem::update(*m_tempRegistry);
					}
				}
				else
				{
					bool anyMoved = false;
					bool anyPinChanged = false;
					for (const auto& entry : m_draggedBalls)
					{
						if (m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
						{
							auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
							rb.isFixed = entry.keepFixed;
							m_tempRegistry->setComponentDirty(rb);
						}
						if (entry.keepFixed != entry.wasFixed)
						{
							anyPinChanged = true;
						}
						if (hasTransform(entry.entity))
						{
							const auto& t = m_tempRegistry->getComponent<Transform>(entry.entity);
							if (glm::length2(vec2(t.position.x, t.position.y) - entry.startPos) > 1e-6f)
							{
								anyMoved = true;
							}
						}
					}
					if (m_hasPendingBallDragUndo && (anyMoved || anyPinChanged || m_resizedLinksDuringBallDrag))
					{
						commitUndoState(m_pendingBallDragUndo);
					}
					m_hasPendingBallDragUndo = false;
					m_resizedLinksDuringBallDrag = false;
					m_dragHasMoved = false;
					m_draggedBalls.clear();
					m_leftAction = LeftAction::None;
				}
				return;
			}

			if (m_leftAction == LeftAction::DragLink)
			{
				if (!leftHeld)
				{
					if (m_modifyDragActive)
					{
						DistanceLink* released = findLinkByConstraint(m_draggedLinkConstraint);
						if (released != nullptr && std::abs(released->restDistance - m_linkDragStartDist) > 1e-4f)
						{
							commitUndoState(m_pendingLinkDragUndo);
						}
						m_hasPendingLinkDragUndo = false;
					}
					else if (m_modifyPressPending)
					{
						m_hasPendingLinkDragUndo = false;
						if (isValidEntityId(m_modifyPressedLink))
						{
							if (isShiftHeld())
							{
								toggleLinkSelection(m_modifyPressedLink);
							}
							else
							{
								selectSingleLink(m_modifyPressedLink);
							}
							if (m_activeSideTab != SideTab::Inspector && m_activeSideTab != SideTab::Links)
							{
								requestSideTab(SideTab::Inspector);
							}
						}
					}
					m_modifyPressPending = false;
					m_modifyDragActive = false;
					m_modifyPressedLink = static_cast<Entity>(-1);
					m_draggedLinkConstraint = static_cast<Entity>(-1);
					m_leftAction = LeftAction::None;
					return;
				}

				if (!m_modifyPressPending || !isValidEntityId(m_modifyPressedLink))
				{
					m_leftAction = LeftAction::None;
					return;
				}

				const float mouseX = m_tempSvc->input().getMouseX();
				const float mouseY = m_tempSvc->input().getMouseY();
				if (!m_modifyDragActive)
				{
					const float moveSq = (mouseX - m_modifyPressMouseX) * (mouseX - m_modifyPressMouseX) +
										 (mouseY - m_modifyPressMouseY) * (mouseY - m_modifyPressMouseY);
					if (moveSq <= MODIFY_DRAG_THRESHOLD_PX * MODIFY_DRAG_THRESHOLD_PX)
					{
						return;
					}
					m_modifyDragActive = true;
					m_draggedLinkConstraint = m_modifyPressedLink;
					if (!isLinkSelected(m_draggedLinkConstraint))
					{
						selectSingleLink(m_draggedLinkConstraint);
					}
				}

				DistanceLink* dragged = findLinkByConstraint(m_draggedLinkConstraint);
				if (dragged == nullptr)
				{
					m_modifyPressPending = false;
					m_modifyDragActive = false;
					m_modifyPressedLink = static_cast<Entity>(-1);
					m_draggedLinkConstraint = static_cast<Entity>(-1);
					m_leftAction = LeftAction::None;
					return;
				}

				const bool fineMode = isShiftHeld();
				const float scale = fineMode ? 0.008f : 0.03f;
				const float snapDiv = fineMode ? 100.0f : 20.0f;
				const float dx = (mouseX - m_linkDragStartX) * scale;
				float newDist = std::round((m_linkDragStartDist + dx) * snapDiv) / snapDiv;
				newDist = (std::clamp)(newDist, minAllowedLinkDistance(dragged->type), MAX_LINK_DISTANCE);
				dragged->restDistance = newDist;
				applyLinkDistance(*dragged);
				return;
			}

			if (m_leftAction == LeftAction::DragShape)
			{
				if (leftHeld)
				{
					const float moveDist = glm::length(mouseWorld - m_dragStartMouseWorld);
					if (moveDist >= worldPerPixel() * 2.0f)
					{
						m_dragHasMoved = true;
						if (!m_draggingBoundShapeHint && isValidEntityId(m_draggedShape) &&
							m_tempRegistry->isEntityAlive(m_draggedShape) &&
							m_tempRegistry->hasComponent<Shape>(m_draggedShape))
						{
							vec2 delta = mouseWorld - m_dragStartMouseWorld;
							if (gridEnabled())
							{
								delta.x = std::round(delta.x / GRID_CELL) * GRID_CELL;
								delta.y = std::round(delta.y / GRID_CELL) * GRID_CELL;
							}
							auto& s = m_tempRegistry->getComponent<Shape>(m_draggedShape);
							std::copy(std::begin(m_dragShapeStartParams), std::end(m_dragShapeStartParams),
									  std::begin(s.parameters));
							Shared::offsetShapeParameters(s, m_tempSvc->shapes(), delta);
							m_tempRegistry->setComponentDirty(s);
						}
					}
				}
				else
				{
					if (m_hasPendingShapeDragUndo && m_dragHasMoved && !m_draggingBoundShapeHint)
					{
						commitUndoState(m_pendingShapeDragUndo);
					}
					m_hasPendingShapeDragUndo = false;
					m_dragHasMoved = false;
					m_draggingBoundShapeHint = false;
					m_draggedShape = INVALID_ENTITY;
					m_leftAction = LeftAction::None;
				}
				return;
			}

			if (m_leftAction == LeftAction::BoxSelect)
			{
				m_boxSelectCurrentWorld = mouseWorld;
				const float dragDistWorld = glm::distance(m_boxSelectStartWorld, m_boxSelectCurrentWorld);
				if (dragDistWorld >= worldPerPixel() * 4.0f)
				{
					const vec2 rMin = glm::min(m_boxSelectStartWorld, m_boxSelectCurrentWorld);
					const vec2 rMax = glm::max(m_boxSelectStartWorld, m_boxSelectCurrentWorld);
					clearLinkSelection();
					clearShapeSelection();
					m_selectedBalls = m_boxSelectBaseBalls;
					for (const auto& b : m_balls)
					{
						if (!hasTransform(b.entity))
						{
							continue;
						}
						const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
						if (t.position.x >= rMin.x && t.position.x <= rMax.x && t.position.y >= rMin.y &&
							t.position.y <= rMax.y)
						{
							if (!isBallSelected(b.entity))
							{
								m_selectedBalls.push_back(b.entity);
							}
						}
					}
				}
				if (!leftHeld)
				{
					if (!m_selectedBalls.empty() && m_activeSideTab != SideTab::Inspector)
					{
						requestSideTab(SideTab::Inspector);
					}
					m_boxSelectBaseBalls.clear();
					m_leftAction = LeftAction::None;
				}
			}
		}

		void handleDeleteKey()
		{
			pruneSelections();
			if (!m_selectedBalls.empty())
			{
				deleteSelectedBalls();
				return;
			}
			if (!m_selectedLinkConstraints.empty())
			{
				deleteSelectedLinks();
				return;
			}
			if (isValidEntityId(m_selectedShape))
			{
				pushUndoState();
				removeShapeEntity(m_selectedShape);
			}
		}

		void handleConstraintClick()
		{
			const Entity hit = pickBallAtMouse();

			if (m_constraintStartBall == static_cast<Entity>(-1))
			{
				if (hit != static_cast<Entity>(-1))
				{
					m_constraintStartBall = hit;
				}
				return;
			}

			if (hit != static_cast<Entity>(-1) && hit != m_constraintStartBall)
			{
				const LinkType type = (m_toolMode == ToolMode::Distance) ? LinkType::Distance : LinkType::Spring;
				addConstraintLink(m_constraintStartBall, hit, type);
			}

			m_constraintStartBall = static_cast<Entity>(-1);
		}

		Entity pickBallAtMouse(float* outDistance = nullptr)
		{
			const vec2 world = getMouseWorldPosition();
			float best = ballPickRadiusWorld();
			Entity bestEntity = static_cast<Entity>(-1);

			for (const auto& b : m_balls)
			{
				if (!hasTransform(b.entity))
					continue;

				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				const vec2 p(t.position.x, t.position.y);
				const float d = length(world - p);
				if (d < best)
				{
					best = d;
					bestEntity = b.entity;
				}
			}

			if (outDistance != nullptr)
			{
				*outDistance = best;
			}
			return bestEntity;
		}

		Entity pickShapeAtMouse()
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr || m_shapes.empty())
			{
				return INVALID_ENTITY;
			}

			const vec2 worldPos = getMouseWorldPosition();
			const float wpp = worldPerPixel();
			const float edgeTol = (wpp > 0.0f) ? (std::clamp)(wpp * 4.0f, 0.03f, 0.18f) : 0.1f;
			const auto& sdfs = m_tempSvc->shapes().getSDFs();
			const float timeNow = m_tempSvc->time().time();

			auto allowsEdgeProximity = [&](const Shape& s) -> bool
			{
				if (Shape2D::getOutlineThickness(s.distanceFieldId, s.parameters) > 0.0f)
				{
					return true;
				}
				return s.distanceFieldId == DefaultShapes::Line &&
					   std::abs(s.parameters[DefaultShapes::Line::Width]) < edgeTol;
			};

			auto isLater = [](uint16_t layer, int32_t order, size_t idx, uint16_t bLayer, int32_t bOrder,
							  size_t bIdx) -> bool
			{
				if (layer != bLayer)
				{
					return layer > bLayer;
				}
				if (order != bOrder)
				{
					return order > bOrder;
				}
				return idx >= bIdx;
			};

			Entity bestInside = INVALID_ENTITY;
			uint16_t bestInsideLayer = 0;
			int32_t bestInsideOrder = (std::numeric_limits<int32_t>::min)();
			size_t bestInsideIdx = 0;

			Entity bestEdge = INVALID_ENTITY;
			float bestEdgeDist = edgeTol;

			Entity bestUnbounded = INVALID_ENTITY;
			uint16_t bestUnboundedLayer = 0;
			int32_t bestUnboundedOrder = (std::numeric_limits<int32_t>::min)();
			size_t bestUnboundedIdx = 0;

			for (size_t i = 0; i < m_shapes.size(); ++i)
			{
				const Entity e = m_shapes[i];
				if (!m_tempRegistry->isEntityAlive(e) || !m_tempRegistry->hasComponent<Shape>(e))
				{
					continue;
				}
				const auto& s = m_tempRegistry->getComponent<Shape>(e);
				if (s.distanceFieldId >= DefaultShapes::COUNT_2D &&
					(s.distanceFieldId >= sdfs.size() || !sdfs[s.distanceFieldId]))
				{
					continue;
				}

				const float dist = m_tempSvc->shapes().evaluateShape2D(s, worldPos, timeNow, 0.0f);
				if (s.distanceFieldId == DefaultShapes::SineWave)
				{
					if (dist <= 0.0f &&
						(bestUnbounded == INVALID_ENTITY ||
						 isLater(s.layer, s.order, i, bestUnboundedLayer, bestUnboundedOrder, bestUnboundedIdx)))
					{
						bestUnbounded = e;
						bestUnboundedLayer = s.layer;
						bestUnboundedOrder = s.order;
						bestUnboundedIdx = i;
					}
					continue;
				}

				if (dist <= 0.0f)
				{
					if (bestInside == INVALID_ENTITY ||
						isLater(s.layer, s.order, i, bestInsideLayer, bestInsideOrder, bestInsideIdx))
					{
						bestInside = e;
						bestInsideLayer = s.layer;
						bestInsideOrder = s.order;
						bestInsideIdx = i;
					}
				}
				else if (dist < bestEdgeDist && allowsEdgeProximity(s))
				{
					bestEdgeDist = dist;
					bestEdge = e;
				}
			}

			if (bestInside != INVALID_ENTITY)
			{
				return bestInside;
			}
			if (bestEdge != INVALID_ENTITY)
			{
				return bestEdge;
			}
			return bestUnbounded;
		}

		void pickViewportTarget(Entity& outBall, int& outLinkIdx, Entity& outShape)
		{
			outBall = INVALID_ENTITY;
			outLinkIdx = -1;
			outShape = INVALID_ENTITY;

			if (m_tempSvc == nullptr || m_tempRegistry == nullptr)
			{
				return;
			}

			float ballDist = 0.0f;
			const Entity hitBall = pickBallAtMouse(&ballDist);

			float linkDist = 0.0f;
			bool linkInsideSpan = false;
			const int hitLink = pickLinkAtMouse(&linkDist, &linkInsideSpan);

			if (isValidEntityId(hitBall) && ballDist <= BALL_WORLD_RADIUS * 0.85f)
			{
				outBall = hitBall;
				return;
			}
			if (hitLink >= 0 && linkInsideSpan)
			{
				outLinkIdx = hitLink;
				return;
			}
			if (isValidEntityId(hitBall))
			{
				outBall = hitBall;
				return;
			}
			if (hitLink >= 0)
			{
				outLinkIdx = hitLink;
				return;
			}
			outShape = pickShapeAtMouse();
		}

		bool linkExists(Entity a, Entity b)
		{
			for (const auto& link : m_links)
			{
				bool sameDir = (link.a == a && link.b == b);
				bool reverseDir = (link.a == b && link.b == a);
				if (sameDir || reverseDir)
					return true;
			}
			return false;
		}

		void addConstraintLink(Entity a, Entity b, LinkType type)
		{
			if (linkExists(a, b))
				return;

			if (!hasTransform(a) || !hasTransform(b))
				return;

			SimulationID idA = getSimulationId(a);
			SimulationID idB = getSimulationId(b);
			if (idA == INVALID_SIMULATION_ID || idB == INVALID_SIMULATION_ID)
				return;

			pushUndoState();

			auto& ta = m_tempRegistry->getComponent<Transform>(a);
			auto& tb = m_tempRegistry->getComponent<Transform>(b);
			vec2 pa(ta.position.x, ta.position.y);
			vec2 pb(tb.position.x, tb.position.y);
			float restDistance = (std::clamp)(length(pb - pa), minAllowedLinkDistance(type), MAX_LINK_DISTANCE);

			Entity constraintEnt = createConstraintComponentEntity(a, b, type, restDistance, SPRING_STIFFNESS);
			if (constraintEnt == INVALID_ENTITY)
			{
				return;
			}

			m_links.push_back({a, b, idA, idB, restDistance, type, constraintEnt});
		}

		void removeConstraintLink(Entity a, Entity b)
		{
			for (size_t i = 0; i < m_links.size();)
			{
				DistanceLink& link = m_links[i];
				bool sameDir = (link.a == a && link.b == b);
				bool reverseDir = (link.a == b && link.b == a);
				if (sameDir || reverseDir)
				{
					removeLinkAt(i);
				}
				else
				{
					++i;
				}
			}
			m_tempRegistry->freeRemovedComponents();
		}

		DistanceLink* findLinkByConstraint(Entity constraintEntity)
		{
			if (constraintEntity == static_cast<Entity>(-1))
			{
				return nullptr;
			}

			for (DistanceLink& link : m_links)
			{
				if (link.constraintEntity == constraintEntity)
				{
					return &link;
				}
			}
			return nullptr;
		}

		int pickLinkAtMouse(float* outDistance = nullptr, bool* outInsideSpan = nullptr)
		{
			const vec2 mouse = getMouseWorldPosition();
			float best = linkPickRadiusWorld();
			int bestIndex = -1;
			bool bestInside = false;

			for (size_t i = 0; i < m_links.size(); ++i)
			{
				const DistanceLink& link = m_links[i];
				if (!hasTransform(link.a) || !hasTransform(link.b))
				{
					continue;
				}

				const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
				const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
				bool inside = false;
				const float d = distanceToSegment(mouse, vec2(ta.position.x, ta.position.y),
												  vec2(tb.position.x, tb.position.y), inside);
				if (d < best)
				{
					best = d;
					bestIndex = static_cast<int>(i);
					bestInside = inside;
				}
			}

			if (outDistance != nullptr)
			{
				*outDistance = best;
			}
			if (outInsideSpan != nullptr)
			{
				*outInsideSpan = bestInside;
			}
			return bestIndex;
		}

		float worldPerPixel() const
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return 0.05f;
			}
			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
			const float halfHeight = (std::max)(1.0f, static_cast<float>(Display::height) * 0.5f);
			return cam.position.z / halfHeight;
		}

		float ballPickRadiusWorld() const
		{
			return (std::max)(BALL_HIT_RADIUS, BALL_PICK_MIN_PIXELS * worldPerPixel());
		}

		float linkPickRadiusWorld() const
		{
			return (std::min)(LINK_PICK_MAX_WORLD, (std::max)(0.16f, LINK_PICK_PIXELS * worldPerPixel()));
		}

		static float distanceToSegment(vec2 p, vec2 a, vec2 b, bool& outInsideSpan)
		{
			const vec2 ab = b - a;
			const float lengthSq = glm::length2(ab);
			if (lengthSq <= 0.0001f)
			{
				outInsideSpan = false;
				return glm::length(p - a);
			}

			const float proj = glm::dot(p - a, ab) / lengthSq;
			outInsideSpan = (proj > 0.0f && proj < 1.0f);
			const float t = (std::clamp)(proj, 0.0f, 1.0f);
			return glm::length(p - (a + ab * t));
		}

		SimulationID getSimulationId(Entity e)
		{
			if (e != static_cast<Entity>(-1) && m_tempRegistry && m_tempRegistry->hasComponent<RigidBody2D>(e))
			{
				return m_tempRegistry->getComponent<RigidBody2D>(e).simulationId;
			}
			return INVALID_SIMULATION_ID;
		}

		void refreshSimulationIds()
		{
			if (!m_tempRegistry)
			{
				return;
			}

			for (auto& b : m_balls)
			{
				if (m_tempRegistry->hasComponent<RigidBody2D>(b.entity))
				{
					b.simulationId = m_tempRegistry->getComponent<RigidBody2D>(b.entity).simulationId;
				}
			}
			for (auto& link : m_links)
			{
				if (m_tempRegistry->hasComponent<RigidBody2D>(link.a))
				{
					link.simulationIdA = m_tempRegistry->getComponent<RigidBody2D>(link.a).simulationId;
				}
				if (m_tempRegistry->hasComponent<RigidBody2D>(link.b))
				{
					link.simulationIdB = m_tempRegistry->getComponent<RigidBody2D>(link.b).simulationId;
				}
			}
		}

		// -----------------------------------------------------------------------
		// Tag editor UI
		// -----------------------------------------------------------------------

		void setToolMode(ToolMode mode)
		{
			if (m_toolMode == mode)
			{
				return;
			}
			m_toolMode = mode;
			m_leftAction = LeftAction::None;
			m_draggedBalls.clear();
			m_draggedShape = INVALID_ENTITY;
			m_draggingBoundShapeHint = false;
			m_boxSelectBaseBalls.clear();
			m_hasPendingBallDragUndo = false;
			m_hasPendingShapeDragUndo = false;
			m_paintChangedAny = false;
			m_constraintStartBall = static_cast<Entity>(-1);
			m_modifyPressPending = false;
			m_modifyDragActive = false;
			m_modifyPressedLink = static_cast<Entity>(-1);
			m_draggedLinkConstraint = static_cast<Entity>(-1);
			m_hasPendingLinkDragUndo = false;
		}

		void paintBallAtMouseNoUndo()
		{
			Entity hit = pickBallAtMouse();
			if (!isValidEntityId(hit))
			{
				return;
			}

			auto& dot = m_tempRegistry->getComponent<Dot>(hit);
			const unsigned int nextMaterial = static_cast<unsigned int>(m_selectedMaterial);
			if (dot.materialId == nextMaterial)
			{
				return;
			}

			dot.materialId = nextMaterial;
			m_paintChangedAny = true;
		}

		vec2 computeBallCentroid() const
		{
			vec2 center(0.0f);
			size_t count = 0;
			for (const auto& b : m_balls)
			{
				if (hasTransform(b.entity))
				{
					const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
					center += vec2(t.position.x, t.position.y);
					++count;
				}
			}
			return (count > 0) ? (center / static_cast<float>(count)) : vec2(0.0f);
		}

		Entity addBuiltinShape(ShapeId shapeType, const vec2* spawnPos = nullptr)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return INVALID_ENTITY;
			}
			pushUndoState();

			const vec2 center = (spawnPos != nullptr) ? *spawnPos : computeBallCentroid();
			Entity e = m_tempRegistry->createEntity();
			if (e == INVALID_ENTITY)
			{
				return INVALID_ENTITY;
			}

			int32_t maxOrder = -1;
			for (Entity other : m_shapes)
			{
				if (m_tempRegistry->hasComponent<Shape>(other))
				{
					const auto& os = m_tempRegistry->getComponent<Shape>(other);
					if (os.layer == 0)
					{
						maxOrder = (std::max)(maxOrder, os.order);
					}
				}
			}

			auto& s = m_tempRegistry->addComponent<Shape>(e);
			s.distanceFieldId = shapeType;
			s.combination = CombinationType::Addition;
			s.hasCollisions = false; // Visual-only by default; PBD handles cluster dynamics
			s.layer = 0;
			s.order = maxOrder + 1;
			s.material = static_cast<uint16_t>((std::clamp)(m_selectedMaterial, 0, 15));
			s.smoothFactor = 1.0f;
			Shared::initDefaultShapeParameters(s, shapeType, center);
			m_tempRegistry->setComponentDirty(s);

			m_shapes.push_back(e);
			rebuildShapesOrder();
			selectShape(e);
			m_tempSvc->render().forceShaderRefresh2D();
			return e;
		}

		Entity addCustomShape(const std::string& path, const vec2* spawnPos = nullptr)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr || path.empty())
			{
				return INVALID_ENTITY;
			}
			const ShapeId id = m_tempSvc->shapes().loadCustomShape(path);
			if (id == 0)
			{
				return INVALID_ENTITY;
			}

			pushUndoState();

			Entity e = m_tempRegistry->createEntity();
			if (e == INVALID_ENTITY)
			{
				return INVALID_ENTITY;
			}

			int32_t maxOrder = -1;
			for (Entity other : m_shapes)
			{
				if (m_tempRegistry->hasComponent<Shape>(other))
				{
					const auto& os = m_tempRegistry->getComponent<Shape>(other);
					if (os.layer == 0)
					{
						maxOrder = (std::max)(maxOrder, os.order);
					}
				}
			}

			auto& s = m_tempRegistry->addComponent<Shape>(e);
			s.distanceFieldId = id;
			s.combination = CombinationType::Addition;
			s.hasCollisions = false;
			s.layer = 0;
			s.order = maxOrder + 1;
			s.material = static_cast<uint16_t>((std::clamp)(m_selectedMaterial, 0, 15));
			s.smoothFactor = 1.0f;
			if (const auto* customData = m_tempSvc->shapes().getCustomShapeData(id))
			{
				std::copy(customData->defaultParameters.begin(), customData->defaultParameters.end(), s.parameters);
			}
			if (spawnPos != nullptr)
			{
				Shared::offsetShapeParameters(s, m_tempSvc->shapes(), *spawnPos);
			}
			m_tempRegistry->setComponentDirty(s);

			m_shapes.push_back(e);
			rebuildShapesOrder();
			selectShape(e);
			m_tempSvc->render().forceShaderRefresh2D();
			return e;
		}

		void removeShapeEntity(Entity e)
		{
			if (!isValidEntityId(e) || m_tempRegistry == nullptr)
			{
				return;
			}
			if (m_tempSvc)
			{
				m_tempSvc->names().removeName(e);
				m_tempSvc->tags().removeAllTags(e);
			}
			m_shapes.erase(std::remove(m_shapes.begin(), m_shapes.end(), e), m_shapes.end());
			if (m_selectedShape == e)
			{
				m_selectedShape = INVALID_ENTITY;
				m_shapeNameEntity = INVALID_ENTITY;
			}
			if (m_bindingPick.shapeEntity == e)
			{
				m_bindingPick = {};
			}
			m_tempRegistry->destroyEntity(e);
			m_tempRegistry->freeRemovedComponents();
			m_tempSvc->render().forceShaderRefresh2D();
		}

		std::string formatBallLabel(Entity e) const
		{
			if (m_tempSvc && m_tempSvc->names().hasName(e))
			{
				return m_tempSvc->names().getEntityName(e) + " (#" + std::to_string(e.id) + ")";
			}
			for (size_t i = 0; i < m_balls.size(); ++i)
			{
				if (m_balls[i].entity == e)
				{
					return "Dot " + std::to_string(i) + " (#" + std::to_string(e.id) + ")";
				}
			}
			return "Entity #" + std::to_string(e.id);
		}

		void handleBindingPickClick()
		{
			const Entity hit = pickBallAtMouse();
			if (!isValidEntityId(hit) || m_tempRegistry == nullptr)
			{
				return;
			}
			if (!m_tempRegistry->isEntityAlive(m_bindingPick.shapeEntity) ||
				!m_tempRegistry->hasComponent<Shape>(m_bindingPick.shapeEntity))
			{
				m_bindingPick = {};
				return;
			}

			if (m_bindingPick.slotIndex >= 0 &&
				m_bindingPick.slotIndex < static_cast<int>(ShapeParamBindings::MAX_SLOTS))
			{
				pushUndoState();
				auto& bindings = m_tempRegistry->hasComponent<ShapeParamBindings>(m_bindingPick.shapeEntity)
									 ? m_tempRegistry->getComponent<ShapeParamBindings>(m_bindingPick.shapeEntity)
									 : m_tempRegistry->addComponent<ShapeParamBindings>(m_bindingPick.shapeEntity);
				auto& slot = bindings.slots[static_cast<size_t>(m_bindingPick.slotIndex)];
				if (m_bindingPick.targetSlotAB == 0)
				{
					slot.entityA = hit;
				}
				else
				{
					slot.entityB = hit;
				}
				m_tempRegistry->setComponentDirty(bindings);
				ShapeBindingSystem::update(*m_tempRegistry);
				m_bindingPick = {};
				return;
			}

			if (m_bindingPick.preset == Shared::ShapeBindingPreset::AttachDot)
			{
				pushUndoState();
				Shared::applyShapeBindingPreset(*m_tempRegistry, m_bindingPick.shapeEntity, m_bindingPick.preset, hit,
												INVALID_ENTITY, m_bindingPick.keepOffset);
				m_bindingPick = {};
				return;
			}

			if (m_bindingPick.presetEntityA == INVALID_ENTITY)
			{
				m_bindingPick.presetEntityA = hit;
				return;
			}

			if (hit != m_bindingPick.presetEntityA)
			{
				pushUndoState();
				Shared::applyShapeBindingPreset(*m_tempRegistry, m_bindingPick.shapeEntity, m_bindingPick.preset,
												m_bindingPick.presetEntityA, hit, m_bindingPick.keepOffset);
				m_bindingPick = {};
			}
		}

		void renderBindingOverlay(ImDrawList* drawList)
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}
			const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());

			// Subtle A/B reference visualization for the currently selected shape
			if (isValidEntityId(m_selectedShape) && m_tempRegistry->isEntityAlive(m_selectedShape) &&
				m_tempRegistry->hasComponent<ShapeParamBindings>(m_selectedShape))
			{
				const auto& bindings = m_tempRegistry->getComponent<ShapeParamBindings>(m_selectedShape);
				std::unordered_set<Entity> markedA;
				std::unordered_set<Entity> markedB;
				for (const auto& slot : bindings.slots)
				{
					if (slot.source == ShapeParamBindingSource::None)
						continue;
					const Entity eA = (slot.entityA == INVALID_ENTITY) ? m_selectedShape : slot.entityA;
					const bool usesB = bindingUsesEntityB(slot.source);
					const Entity eB =
						usesB ? ((slot.entityB == INVALID_ENTITY) ? m_selectedShape : slot.entityB) : INVALID_ENTITY;

					if (m_tempRegistry->isEntityAlive(eA) && hasTransform(eA))
					{
						const vec2 wA(m_tempRegistry->getComponent<Transform>(eA).position);
						const ImVec2 sA = worldToImGuiScreen(cam, wA);
						if (markedA.insert(eA).second)
						{
							drawList->AddCircle(sA, 13.0f, IM_COL32(90, 220, 255, 220), 0, 2.0f);
							drawTextPill(drawList, ImVec2(sA.x + 10.0f, sA.y - 22.0f), IM_COL32(14, 30, 40, 220),
										 IM_COL32(90, 220, 255, 220), IM_COL32(220, 248, 255, 255), "A");
						}
						if (usesB && m_tempRegistry->isEntityAlive(eB) && hasTransform(eB))
						{
							const vec2 wB(m_tempRegistry->getComponent<Transform>(eB).position);
							const ImVec2 sB = worldToImGuiScreen(cam, wB);
							drawList->AddLine(sA, sB, IM_COL32(255, 200, 90, 175), 1.5f);
							if (markedB.insert(eB).second)
							{
								drawList->AddCircle(sB, 16.0f, IM_COL32(255, 195, 75, 220), 0, 2.0f);
								drawTextPill(drawList, ImVec2(sB.x + 10.0f, sB.y + 4.0f), IM_COL32(42, 30, 12, 220),
											 IM_COL32(255, 195, 75, 220), IM_COL32(255, 240, 200, 255), "B");
							}
						}
					}
				}
			}

			if (!m_bindingPick.active)
			{
				return;
			}

			const bool pickingB = (m_bindingPick.slotIndex == -1 && m_bindingPick.presetEntityA != INVALID_ENTITY) ||
								  (m_bindingPick.slotIndex >= 0 && m_bindingPick.targetSlotAB == 1);
			drawTextPill(drawList, ImVec2(14.0f, viewportTop() + 10.0f), IM_COL32(18, 34, 44, 235),
						 IM_COL32(85, 200, 240, 240), IM_COL32(220, 245, 255, 255),
						 pickingB ? "Pick Dot B for binding (Esc/RMB cancel)"
								  : "Pick Dot A for binding (Esc/RMB cancel)");

			if (m_bindingPick.presetEntityA != INVALID_ENTITY && hasTransform(m_bindingPick.presetEntityA))
			{
				const vec2 wA(m_tempRegistry->getComponent<Transform>(m_bindingPick.presetEntityA).position);
				const ImVec2 sA = worldToImGuiScreen(cam, wA);
				drawList->AddCircle(sA, 15.0f, IM_COL32(90, 220, 255, 255), 0, 2.5f);
			}

			if (isMouseInViewport())
			{
				const Entity hover = pickBallAtMouse();
				if (isValidEntityId(hover) && hasTransform(hover))
				{
					const vec2 wH(m_tempRegistry->getComponent<Transform>(hover).position);
					const ImVec2 sH = worldToImGuiScreen(cam, wH);
					drawList->AddCircle(sH, 16.0f, pickingB ? IM_COL32(255, 195, 75, 255) : IM_COL32(90, 220, 255, 255),
										0, 2.5f);
				}
			}
		}

		void renderShapesTab()
		{
			if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
			{
				return;
			}

			static const char* builtin2DNames[] = {
#define WEIRD_CLUSTER_SHAPE_NAME(Name, params, expr) #Name,
				WEIRD_BUILTIN_SHAPES_2D(WEIRD_CLUSTER_SHAPE_NAME)
#undef WEIRD_CLUSTER_SHAPE_NAME
			};

			const float avail = ImGui::GetContentRegionAvail().x;
			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			ImGui::SetNextItemWidth((std::max)(80.0f, avail - 66.0f - spacing));
			ImGui::Combo("##NewShapeType", &m_newBuiltinShapeType, builtin2DNames, IM_ARRAYSIZE(builtin2DNames));
			ImGui::SameLine();
			if (ImGui::Button("Add##AddShape", ImVec2(66.0f, 0.0f)))
			{
				const Entity created = addBuiltinShape(static_cast<ShapeId>(m_newBuiltinShapeType));
				if (isValidEntityId(created))
				{
					selectShape(created);
				}
			}

			if (ImGui::Button("Add .weirdshape...", ImVec2(-1.0f, 22.0f)))
			{
				m_cachedCustomShapeEntries =
					Shared::collectProjectCustomShapes(ToolsSession::getInstance().getActiveProjectRoot());
				ImGui::OpenPopup("##AddCustomShapePopup");
			}
			if (ImGui::BeginPopup("##AddCustomShapePopup"))
			{
				for (const auto& entry : m_cachedCustomShapeEntries)
				{
					if (ImGui::Selectable(entry.label.c_str()))
					{
						addCustomShape(entry.fullPath);
						ImGui::CloseCurrentPopup();
					}
				}
				if (!m_cachedCustomShapeEntries.empty())
				{
					ImGui::Separator();
				}
				if (ImGui::Selectable("Browse..."))
				{
					m_hasPendingCustomShapePos = false;
					openCustomShapeDialog();
					ImGui::CloseCurrentPopup();
				}
				ImGui::EndPopup();
			}

			// List of cluster shapes
			if (m_shapes.empty())
			{
				ImGui::Spacing();
				ImGui::TextDisabled("No shapes in cluster.");
				return;
			}

			Entity toDelete = INVALID_ENTITY;
			ImGui::BeginChild("##ShapesList", ImVec2(0.0f, 145.0f), true);
			for (size_t i = 0; i < m_shapes.size(); ++i)
			{
				Entity se = m_shapes[i];
				if (!m_tempRegistry->isEntityAlive(se) || !m_tempRegistry->hasComponent<Shape>(se))
					continue;
				const auto& s = m_tempRegistry->getComponent<Shape>(se);
				const std::string baseName = m_tempSvc->names().hasName(se)
												 ? m_tempSvc->names().getEntityName(se)
												 : Shared::getShapeDisplayName(s, m_tempSvc->shapes());
				const bool hasBind = m_tempRegistry->hasComponent<ShapeParamBindings>(se) &&
									 m_tempRegistry->getComponent<ShapeParamBindings>(se).hasAnyBinding();
				const std::string prefix =
					(s.layer == Shape::GLOBAL_LAYER) ? "[G] " : ("[L" + std::to_string(s.layer) + "] ");
				const std::string suffix = hasBind ? " [B]" : "";
				const std::string label = prefix + baseName + suffix + " (#" + std::to_string(se.id) + ")";

				ImGui::PushID(static_cast<int>(se.id));
				const bool selected = (m_selectedShape == se);
				const float rowW = ImGui::GetContentRegionAvail().x;
				if (ImGui::Selectable(label.c_str(), selected, 0, ImVec2((std::max)(60.0f, rowW - 28.0f), 0.0f)))
				{
					selectShape(se);
				}
				bool rowHovered = ImGui::IsItemHovered();
				ImGui::SameLine();
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.2f, 0.2f, 0.85f));
				if (ImGui::SmallButton("X"))
				{
					toDelete = se;
				}
				rowHovered |= ImGui::IsItemHovered();
				ImGui::PopStyleColor();
				if (rowHovered)
				{
					m_uiHoveredShape = se;
				}
				ImGui::PopID();
			}
			ImGui::EndChild();

			if (toDelete != INVALID_ENTITY)
			{
				pushUndoState();
				removeShapeEntity(toDelete);
			}

			// Inspector for the selected shape
			if (isValidEntityId(m_selectedShape) && m_tempRegistry->isEntityAlive(m_selectedShape) &&
				m_tempRegistry->hasComponent<Shape>(m_selectedShape))
			{
				ImGui::Spacing();
				ImGui::Separator();
				renderSelectedShapeInspector();
			}
		}

		void renderSelectedShapeInspector()
		{
			if (!isValidEntityId(m_selectedShape) || !m_tempRegistry->isEntityAlive(m_selectedShape) ||
				!m_tempRegistry->hasComponent<Shape>(m_selectedShape))
			{
				return;
			}
			if (m_shapeNameEntity != m_selectedShape)
			{
				m_shapeNameEntity = m_selectedShape;
				const std::string curName = m_tempSvc->names().hasName(m_selectedShape)
												? m_tempSvc->names().getEntityName(m_selectedShape)
												: "";
				std::snprintf(m_shapeNameBuf, sizeof(m_shapeNameBuf), "%s", curName.c_str());
			}
			const bool submittedShapeName = ImGui::InputText(
				"Local Name##ShapeName", m_shapeNameBuf, sizeof(m_shapeNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
			if (submittedShapeName || ImGui::IsItemDeactivatedAfterEdit())
			{
				const std::string newName(m_shapeNameBuf);
				const std::string oldName = m_tempSvc->names().hasName(m_selectedShape)
												? m_tempSvc->names().getEntityName(m_selectedShape)
												: "";
				if (newName != oldName)
				{
					pushUndoState();
					if (!newName.empty())
					{
						m_tempSvc->names().setName(m_selectedShape, newName);
					}
					else
					{
						m_tempSvc->names().removeName(m_selectedShape);
					}
				}
			}

			const Entity camEntity = m_tempSvc->render().getCameraEntity();
			Shared::ShapeInspectorCallbacks shapeCb;
			shapeCb.syncTransformOnPosDrag = false;
			shapeCb.onBeforeEdit = [&]() { pushUndoState(); };
			shapeCb.onModified = [&](uint32_t) { m_tempSvc->render().forceShaderRefresh2D(); };
			shapeCb.onEditCustomShape = [&](const std::string& filePath)
			{ ToolsSession::getInstance().openShapeInEditor(*m_tempSvc, SCENE_CLUSTER_EDITOR, filePath); };
			shapeCb.onReloadCustomShape = [&](const std::string& filePath)
			{
				m_tempSvc->shapes().reloadCustomShape(filePath);
				m_tempSvc->render().forceShaderRefresh2D();
			};
			shapeCb.onRemoveShape = [&](Entity ent)
			{
				pushUndoState();
				removeShapeEntity(ent);
			};
			shapeCb.onSetLayer = [&](Entity ent, uint16_t newLayer)
			{
				pushUndoState();
				if (Shared::setShapeLayer(*m_tempRegistry, ent, newLayer, camEntity, &m_tempSvc->serialization()))
				{
					rebuildShapesOrder();
					m_tempSvc->render().forceShaderRefresh2D();
				}
			};
			shapeCb.onMoveOrder = [&](Entity ent, int delta)
			{
				pushUndoState();
				if (Shared::moveShapeOrderInLayer(*m_tempRegistry, ent, delta, camEntity, &m_tempSvc->serialization()))
				{
					rebuildShapesOrder();
					m_tempSvc->render().forceShaderRefresh2D();
				}
			};
			shapeCb.onMoveToEdge = [&](Entity ent, bool toEnd)
			{
				pushUndoState();
				if (Shared::moveShapeToLayerEdge(*m_tempRegistry, ent, toEnd, camEntity, &m_tempSvc->serialization()))
				{
					rebuildShapesOrder();
					m_tempSvc->render().forceShaderRefresh2D();
				}
			};

			Shared::renderShapeInspector(m_selectedShape, *m_tempRegistry, *m_tempSvc,
										 m_tempSvc->render().getContext2D(), m_shapeInspectorState, shapeCb);

			Shared::ShapeBindingInspectorCallbacks bindCb;
			bindCb.onBeforeEdit = [&]() { pushUndoState(); };
			bindCb.onModified = [&]() { m_tempSvc->render().forceShaderRefresh2D(); };
			bindCb.getCandidates = [&]() -> std::vector<Shared::ShapeBindingCandidate>
			{
				std::vector<Shared::ShapeBindingCandidate> out;
				out.reserve(m_balls.size());
				for (const auto& b : m_balls)
				{
					if (m_tempRegistry->isEntityAlive(b.entity) && hasTransform(b.entity))
					{
						out.push_back({b.entity, formatBallLabel(b.entity)});
					}
				}
				return out;
			};
			bindCb.onStartViewportPick = [&](const Shared::ShapeBindingPickRequest& req) { m_bindingPick = req; };

			Shared::renderShapeBindingInspector(m_selectedShape, *m_tempRegistry, *m_tempSvc, &m_bindingPick, bindCb);
		}

		void loadCluster(const std::string& path, bool addToRecent = true, bool preserveSuppress = false)
		{
			if (!std::filesystem::exists(path))
			{
				WeirdEngine::Logger::error("[ClusterEditor] Cannot load cluster: file does not exist: " + path);
				return;
			}

			clearCluster();
			clearUndoHistory();
			markClusterClean();
			syncResourceBasePath(path);

			m_currentFilePath = path;
			if (!preserveSuppress)
			{
				m_suppressRecentForCurrentFile = !addToRecent;
			}
			if (addToRecent)
			{
				ToolsSession::getInstance().addRecentCluster(path);
			}
			std::string stem = std::filesystem::path(path).stem().string();
			if (!stem.empty())
			{
				std::snprintf(m_fileNameBuf, sizeof(m_fileNameBuf), "%s", stem.c_str());
			}

			// Load the file via SceneSerializer (passing outEntities avoids overwriting ClusterEditor materials)
			SceneSerializer::NameMap loadedNames;
			std::vector<Entity> loadedEntities;
			SceneSerializer::load(*this, path, &loadedNames, false, &loadedEntities);

			for (const auto& [name, entity] : loadedNames)
			{
				m_tempSvc->names().setName(entity, name);
			}

			rebuildTrackedEntitiesFromRegistry();
			ShapeBindingSystem::update(*m_tempRegistry);
			m_tempSvc->render().forceShaderRefresh2D();

			if (m_menuBarHeight > 0.0f)
			{
				frameCluster();
			}

			std::string loadMsg = "[ClusterEditor] Loaded " + std::to_string(m_balls.size()) + " balls, " +
								  std::to_string(m_links.size()) + " links, and " + std::to_string(m_shapes.size()) +
								  " shapes from " + path;
			WeirdEngine::Logger::log(loadMsg);
		}

		void onEntityShapeCollision(Registry& registry, ServiceProvider& services,
									WeirdEngine::EntityShapeCollisionEvent& event) override
		{
			m_tempRegistry = &registry;
			m_tempSvc = &services;
		}
	};
} // namespace WeirdEngine::Tools
