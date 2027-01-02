#include "cluster-editor/ClusterEditor.h"

namespace WeirdEngine::Tools
{
	void ClusterEditor::renderMenuBar()
	{
		const auto confirmLeave = [this](std::function<void()> proceed) { confirmLeaveCluster(std::move(proceed)); };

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
				ImGui::Separator();
				bool anySelectedHasDot = false;
				bool anySelectedMissingDot = false;
				for (Entity e : m_selectedBalls)
				{
					if (isValidEntityId(e) && m_tempRegistry->isEntityAlive(e))
					{
						if (m_tempRegistry->hasComponent<Dot>(e))
						{
							anySelectedHasDot = true;
						}
						else
						{
							anySelectedMissingDot = true;
						}
					}
				}
				bool anyBallHasDot = false;
				bool anyBallMissingDot = false;
				for (const auto& b : m_balls)
				{
					if (isValidEntityId(b.entity) && m_tempRegistry->isEntityAlive(b.entity))
					{
						if (m_tempRegistry->hasComponent<Dot>(b.entity))
						{
							anyBallHasDot = true;
						}
						else
						{
							anyBallMissingDot = true;
						}
					}
				}
				if (ImGui::MenuItem("Remove Dot Renderer (Selected)", nullptr, false, anySelectedHasDot))
				{
					setSelectedBallsDotRenderer(false);
				}
				if (ImGui::MenuItem("Add Dot Renderer (Selected)", nullptr, false, anySelectedMissingDot))
				{
					setSelectedBallsDotRenderer(true);
				}
				ImGui::Separator();
				if (ImGui::MenuItem("Remove All Dot Renderers", nullptr, false, anyBallHasDot))
				{
					setAllBallsDotRenderer(false);
				}
				if (ImGui::MenuItem("Add All Dot Renderers", nullptr, false, anyBallMissingDot))
				{
					setAllBallsDotRenderer(true);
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
					auto& camTransform = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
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
				ImGui::Separator();
				ImGui::MenuItem("Show Gizmos", "H", &m_showGizmos);
				ImGui::EndMenu();
			}

			if (ImGui::BeginMenu("Simulation"))
			{
				if (ImGui::MenuItem(m_isSimulating ? "Stop Simulation" : "Start Simulation", "Space"))
				{
					toggleSimulation();
				}
				ImGui::Separator();
				if (ImGui::DragFloat("Gravity", &m_playGravity, 0.1f, -50.0f, 50.0f, "%.1f") && m_isSimulating)
				{
					m_tempSvc->physics().setGravity(m_gravityEnabled ? m_playGravity : 0.0f);
				}
				if (ImGui::DragFloat("Damping", &m_playDamping, 0.001f, 0.0f, 1.0f, "%.3f") && m_isSimulating)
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

	void ClusterEditor::renderModeToolbar()
	{
		const float winH = ImGui::GetIO().DisplaySize.y > 0.0f ? ImGui::GetIO().DisplaySize.y
															   : static_cast<float>((std::max)(1, Display::height));
		const float barH = (std::max)(1.0f, winH - m_menuBarHeight);
		ImGui::SetNextWindowPos(ImVec2(0.0f, m_menuBarHeight), ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(LEFT_BAR_WIDTH, barH), ImGuiCond_Always);

		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
									   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
									   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
									   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavFocus;

		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.14f, 0.14f, 0.155f, 1.0f));

		if (ImGui::Begin("##ClusterModeToolbar", nullptr, flags))
		{
			ImGui::TextDisabled("Edit [Tab]");
			struct EditTargetDef
			{
				const char* label;
				EditTarget target;
				ImVec4 activeColor;
				const char* tooltip;
			};
			static constexpr EditTargetDef editTargets[3] = {
				{"Dots", EditTarget::Dots, ImVec4(0.18f, 0.52f, 0.72f, 1.0f),
				 "Edit dots only: click, drag, or box-select dots. (Tab / Shift+Tab)"},
				{"Shapes", EditTarget::Shapes, ImVec4(0.50f, 0.34f, 0.72f, 1.0f),
				 "Edit shapes only: click or drag shapes. (Tab / Shift+Tab)"},
				{"Constraints", EditTarget::Constraints, ImVec4(0.72f, 0.45f, 0.14f, 1.0f),
				 "Edit constraints only: click or drag links to adjust rest distance. (Tab / Shift+Tab)"},
			};

			for (int i = 0; i < 3; ++i)
			{
				const bool selected = (m_editTarget == editTargets[i].target);
				if (selected)
				{
					ImGui::PushStyleColor(ImGuiCol_Button, editTargets[i].activeColor);
					ImGui::PushStyleColor(ImGuiCol_ButtonHovered, editTargets[i].activeColor);
				}
				if (ImGui::Button(editTargets[i].label, ImVec2(-1.0f, 24.0f)))
				{
					setEditTarget(editTargets[i].target);
				}
				if (selected)
				{
					ImGui::PopStyleColor(2);
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", editTargets[i].tooltip);
				}
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			struct ToolDef
			{
				const char* label;
				ToolMode mode;
				ImVec4 activeColor;
				const char* tooltip;
			};
			static constexpr ToolDef dotTools[3] = {
				{"Select [1]", ToolMode::Select, ImVec4(0.18f, 0.52f, 0.72f, 1.0f),
				 "Select & move dots. Drag empty space to box-select. Shift+click for multi-select."},
				{"Add Dot [2]", ToolMode::Add, ImVec4(0.20f, 0.58f, 0.36f, 1.0f),
				 "Click to spawn a dot with the active material."},
				{"Paint [3]", ToolMode::Paint, ImVec4(0.56f, 0.30f, 0.68f, 1.0f),
				 "Click or drag across dots to paint them with the active material."},
			};
			static constexpr ToolDef shapeTools[2] = {
				{"Select [1]", ToolMode::Select, ImVec4(0.50f, 0.34f, 0.72f, 1.0f), "Select & drag unbound shapes."},
				{"Add Shape [2]", ToolMode::AddShape, ImVec4(0.20f, 0.58f, 0.36f, 1.0f),
				 "Pick a primitive or custom shape from the palette. Click to place, or drag to position until "
				 "released."},
			};
			static constexpr ToolDef constraintTools[3] = {
				{"Select [1]", ToolMode::Select, ImVec4(0.72f, 0.45f, 0.14f, 1.0f),
				 "Select constraints. Drag sideways to adjust rest distance (Shift = fine)."},
				{"Spring [2]", ToolMode::Spring, ImVec4(0.72f, 0.45f, 0.14f, 1.0f),
				 "Click A then B, or hold & drag across dots to chain spring links."},
				{"Distance [3]", ToolMode::Distance, ImVec4(0.16f, 0.50f, 0.68f, 1.0f),
				 "Click A then B, or hold & drag across dots to chain rigid distance constraints."},
			};

			const ToolDef* activeTools = dotTools;
			int activeToolCount = 3;
			if (m_editTarget == EditTarget::Shapes)
			{
				activeTools = shapeTools;
				activeToolCount = 2;
			}
			else if (m_editTarget == EditTarget::Constraints)
			{
				activeTools = constraintTools;
				activeToolCount = 3;
			}

			for (int i = 0; i < activeToolCount; ++i)
			{
				const bool selected = (m_toolMode == activeTools[i].mode);
				if (selected)
				{
					ImGui::PushStyleColor(ImGuiCol_Button, activeTools[i].activeColor);
					ImGui::PushStyleColor(ImGuiCol_ButtonHovered, activeTools[i].activeColor);
				}
				if (ImGui::Button(activeTools[i].label, ImVec2(-1.0f, 28.0f)))
				{
					setToolMode(activeTools[i].mode);
				}
				if (selected)
				{
					ImGui::PopStyleColor(2);
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", activeTools[i].tooltip);
				}
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			if (m_editTarget == EditTarget::Dots || m_editTarget == EditTarget::Shapes)
			{
				ImGui::TextDisabled("Material (%d)", m_selectedMaterial);
				const float swSpacing = 4.0f;
				const float sw =
					(std::max)(16.0f, std::floor((ImGui::GetContentRegionAvail().x - swSpacing * 3.0f) / 4.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(swSpacing, swSpacing));
				for (int i = 0; i < 16; ++i)
				{
					if (i % 4 != 0)
					{
						ImGui::SameLine(0.0f, swSpacing);
					}
					ImGui::PushID(i);
					const bool sel = (m_selectedMaterial == i);
					const vec4 c = m_tempSvc->materials2D().get(static_cast<uint16_t>(i)).color;
					if (sel)
					{
						ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.5f);
						ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
					}
					if (ImGui::ColorButton("##ToolbarMatSw", ImVec4(c.x, c.y, c.z, 1.0f),
										   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
										   ImVec2(sw, sw)))
					{
						m_selectedMaterial = i;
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
				ImGui::PopStyleVar();

				ImGui::Spacing();
				ImGui::Separator();
				ImGui::Spacing();
			}

			ImGui::TextDisabled("Grid");
			ImGui::SetNextItemWidth(-1.0f);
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

			ImGui::Spacing();
			if (m_showGizmos)
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.72f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.58f, 0.78f, 1.0f));
			}
			if (ImGui::Button(m_showGizmos ? "Gizmos [H]" : "Gizmos off", ImVec2(-1.0f, 24.0f)))
			{
				m_showGizmos = !m_showGizmos;
			}
			if (m_showGizmos)
			{
				ImGui::PopStyleColor(2);
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"Toggle editor gizmos (hidden dots, pins, outlines, constraints, binding markers). [H]");
			}
		}
		ImGui::End();

		ImGui::PopStyleColor();
		ImGui::PopStyleVar(3);
	}

	void ClusterEditor::renderBottomBar()
	{
		const float viewW = viewportWidth();
		ImGui::SetNextWindowPos(ImVec2(viewportLeft(), viewportBottom()), ImGuiCond_Always);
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
				std::snprintf(hintBuf, sizeof(hintBuf), "Click or drag to next dot (Esc / RMB cancels)");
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
					switch (m_editTarget)
					{
						case EditTarget::Dots:
							std::snprintf(hintBuf, sizeof(hintBuf),
										  "[Dots] LMB select/drag/box  |  Tab mode  |  RMB/MMB pan  |  Wheel zoom");
							break;
						case EditTarget::Shapes:
							std::snprintf(hintBuf, sizeof(hintBuf),
										  "[Shapes] LMB select/drag shape  |  Tab mode  |  RMB/MMB pan  |  Wheel zoom");
							break;
						case EditTarget::Constraints:
							std::snprintf(
								hintBuf, sizeof(hintBuf),
								"[Constraints] LMB select/drag rest dist  |  Tab mode  |  RMB/MMB pan  |  Wheel zoom");
							break;
					}
				}
			}
			else if (m_toolMode == ToolMode::Add)
			{
				std::snprintf(hintBuf, sizeof(hintBuf), "LMB spawn dot (mat %d)  |  RMB/MMB pan  |  Wheel zoom",
							  m_selectedMaterial);
			}
			else if (m_toolMode == ToolMode::AddShape)
			{
				std::snprintf(hintBuf, sizeof(hintBuf),
							  "LMB click or drag to place shape (%s)  |  Tab mode  |  RMB/MMB pan",
							  selectedAddShapeLabel().c_str());
			}
			else if (m_toolMode == ToolMode::Spring || m_toolMode == ToolMode::Distance)
			{
				std::snprintf(
					hintBuf, sizeof(hintBuf),
					"LMB click A -> B or hold & drag across dots to chain  |  Esc/RMB cancel  |  RMB/MMB pan");
			}
			else if (m_toolMode == ToolMode::Paint)
			{
				std::snprintf(hintBuf, sizeof(hintBuf), "LMB click or drag to paint dots (mat %d)  |  RMB/MMB pan",
							  m_selectedMaterial);
			}

			const float rightGroupW = 235.0f;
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
				if (ImGui::Button("Stop Sim (Space)", ImVec2(145.0f, 26.0f)))
				{
					toggleSimulation();
				}
				ImGui::PopStyleColor();
			}
			else
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.72f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.58f, 0.84f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.40f, 0.62f, 1.0f));
				if (ImGui::Button("Simulate (Space)", ImVec2(145.0f, 26.0f)))
				{
					toggleSimulation();
				}
				ImGui::PopStyleColor(3);
			}
			if (ImGui::IsItemHovered())
			{
				if (m_isSimulating)
				{
					ImGui::SetTooltip("Stop physics preview and rewind to pre-simulation state (Space).");
				}
				else
				{
					ImGui::SetTooltip("Preview physics in the editor (enables gravity & damping, rewinds on stop).");
				}
			}
		}
		ImGui::End();

		ImGui::PopStyleColor();
		ImGui::PopStyleVar(3);
	}

	void ClusterEditor::renderClustersSection()
	{
		if (!ImGui::CollapsingHeader("Layout & Relaxation", ImGuiTreeNodeFlags_DefaultOpen))
		{
			return;
		}

		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float buttonWidth = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;

		if (m_relax.active)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.25f, 0.25f, 1.0f));
			if (ImGui::Button("Stop Relaxing", ImVec2(buttonWidth, 26.0f)))
			{
				m_relax.active = false;
				m_relax.velocities.clear();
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
			ImGui::SetTooltip("Set every constraint's rest distance to its current endpoint distance without moving "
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
		if (ImGui::SliderFloat("##rotateDeg", &m_rotate.dragAngleDeg, -180.0f, 180.0f, "%.1f deg"))
		{
			if (!m_rotate.dragging)
			{
				if (collectBallPositionsAndCentroid(m_rotate.startPositions, m_rotate.startCenter))
				{
					m_rotate.undoState = captureUndoState();
					m_rotate.hasUndo = true;
					m_rotate.dragging = true;
					m_relax.active = false;
					m_relax.velocities.clear();
				}
			}
			if (m_rotate.dragging)
			{
				applyRotationFromPositions(m_rotate.startPositions, m_rotate.startCenter, m_rotate.dragAngleDeg);
			}
		}
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("Drag to rotate all entities around their center (Ctrl+Click to type angle)");
		}
		if (m_rotate.dragging && (ImGui::IsItemDeactivatedAfterEdit() || !ImGui::IsItemActive()))
		{
			if (m_rotate.hasUndo && std::abs(m_rotate.dragAngleDeg) > 1e-4f)
			{
				commitUndoState(m_rotate.undoState);
			}
			resetRotateDragState();
		}

		const float rotBtnW = (ImGui::GetContentRegionAvail().x - spacing * 3.0f) * 0.25f;
		const float stepAngles[4] = {-90.0f, -15.0f, 15.0f, 90.0f};
		const char* stepLabels[4] = {"-90", "-15", "+15", "+90"};
		const char* stepTips[4] = {"Rotate 90 deg CW", "Rotate 15 deg CW", "Rotate 15 deg CCW", "Rotate 90 deg CCW"};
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

		if (m_relax.active)
		{
			ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Relaxing... (drift: %.4f, step %d)", m_relax.maxDrift,
							   m_relax.stepCount);
		}
		else if (m_relax.stable)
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
			ImGui::SliderFloat("Repulsion", &m_relax.repulsionStrength, 1.0f, 20.0f, "%.1f");
			ImGui::SliderFloat("Speed", &m_relax.speed, 0.2f, 3.0f, "%.1f");
			ImGui::TreePop();
		}

		ImGui::Spacing();
		ImGui::SeparatorText("Dot Renderers");
		bool anyBallHasDot = false;
		bool anyBallMissingDot = false;
		for (const auto& b : m_balls)
		{
			if (isValidEntityId(b.entity) && m_tempRegistry->isEntityAlive(b.entity))
			{
				if (m_tempRegistry->hasComponent<Dot>(b.entity))
				{
					anyBallHasDot = true;
				}
				else
				{
					anyBallMissingDot = true;
				}
			}
		}
		if (!anyBallHasDot)
		{
			ImGui::BeginDisabled();
		}
		if (ImGui::Button("Remove All", ImVec2(buttonWidth, 24.0f)))
		{
			setAllBallsDotRenderer(false);
		}
		if (!anyBallHasDot)
		{
			ImGui::EndDisabled();
		}
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("Remove Dot renderer component from all physics bodies in this cluster");
		}
		ImGui::SameLine();
		if (!anyBallMissingDot)
		{
			ImGui::BeginDisabled();
		}
		if (ImGui::Button("Add All", ImVec2(buttonWidth, 24.0f)))
		{
			setAllBallsDotRenderer(true);
		}
		if (!anyBallMissingDot)
		{
			ImGui::EndDisabled();
		}
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("Add Dot renderer component to all physics bodies missing one");
		}
	}

	void ClusterEditor::renderSidePanel()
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
						else if (isValidEntityId(m_selectedShape) && m_tempRegistry->isEntityAlive(m_selectedShape) &&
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

		// Frame the interactive viewport between the left toolbar, bottom bar, and right panel.
		ImGui::GetForegroundDrawList()->AddRect(ImVec2(viewportLeft() + 1.0f, viewportTop() + 1.0f),
												ImVec2(viewportRight() - 1.0f, viewportBottom() - 1.0f),
												IM_COL32(60, 60, 66, 255));
	}

	void ClusterEditor::refreshCustomShapeEntries()
	{
		m_cachedCustomShapeEntries =
			Shared::collectProjectCustomShapes(ToolsSession::getInstance().getActiveProjectRoot());
	}

	std::string ClusterEditor::selectedAddShapeLabel() const
	{
		if (m_addShapeIsCustom && !m_selectedAddCustomShapePath.empty())
		{
			return std::filesystem::path(m_selectedAddCustomShapePath).filename().string();
		}
		for (const auto& [name, id] : Shared::getBuiltin2DPrimitives())
		{
			if (id == m_selectedAddShapeId)
			{
				return name;
			}
		}
		return "Circle";
	}

	void ClusterEditor::renderAddShapeWindow()
	{
		if (m_editTarget != EditTarget::Shapes || m_toolMode != ToolMode::AddShape)
		{
			return;
		}

		ImGui::SetNextWindowPos(ImVec2(viewportLeft() + 10.0f, viewportTop() + 10.0f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSizeConstraints(
			ImVec2(190.0f, 120.0f), ImVec2(300.0f, (std::max)(220.0f, viewportBottom() - viewportTop() - 24.0f)));

		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
									   ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_AlwaysAutoResize;

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 4.0f));
		if (ImGui::Begin("Add Shape##ClusterAddShapePalette", nullptr, flags))
		{
			ImGui::TextDisabled("Selected: %s", selectedAddShapeLabel().c_str());
			ImGui::Separator();

			if (ImGui::CollapsingHeader("Primitives", ImGuiTreeNodeFlags_DefaultOpen))
			{
				for (const auto& [name, id] : Shared::getBuiltin2DPrimitives())
				{
					const bool selected = (!m_addShapeIsCustom && m_selectedAddShapeId == id);
					if (ImGui::Selectable(name, selected))
					{
						m_addShapeIsCustom = false;
						m_selectedAddShapeId = id;
					}
				}
			}

			if (ImGui::CollapsingHeader("Custom Shapes", ImGuiTreeNodeFlags_DefaultOpen))
			{
				Shared::renderHierarchicalAssetTreeItems(
					m_cachedCustomShapeEntries, m_addShapeIsCustom ? m_selectedAddCustomShapePath : std::string{},
					[&](const std::string& fullPath)
					{
						m_addShapeIsCustom = true;
						m_selectedAddCustomShapePath = fullPath;
					},
					"No custom shape assets in project");

				if (!m_cachedCustomShapeEntries.empty())
				{
					ImGui::Separator();
				}
				if (ImGui::Selectable("Browse..."))
				{
					m_hasPendingCustomShapePos = false;
					m_pickCustomShapeForAddTool = true;
					openCustomShapeDialog();
				}
				if (ImGui::Selectable("New Shape..."))
				{
					requestNewCustomShape(true);
				}
			}
		}
		ImGui::End();
		ImGui::PopStyleVar(2);
	}

	void ClusterEditor::renderNewShapeModal()
	{
		if (m_openNewShapeModal)
		{
			ImGui::OpenPopup("Create New Shape");
			m_openNewShapeModal = false;
		}
		if (ImGui::BeginPopupModal("Create New Shape", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Enter name for the new custom shape asset:");
			if (ImGui::IsWindowAppearing())
			{
				ImGui::SetKeyboardFocusHere();
			}
			const bool enterPressed = ImGui::InputText("##NewShapeName", m_newShapeNameBuf, sizeof(m_newShapeNameBuf),
													   ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::Spacing();
			if (ImGui::Button("Create & Open", ImVec2(120.0f, 0.0f)) || enterPressed)
			{
				const std::string createdPath = createNewShapeAsset(m_newShapeNameBuf);
				if (!createdPath.empty() && m_tempSvc != nullptr)
				{
					if (m_newShapeForAddTool)
					{
						m_addShapeIsCustom = true;
						m_selectedAddCustomShapePath = createdPath;
					}
					else
					{
						addCustomShape(createdPath);
					}
					ImGui::CloseCurrentPopup();
					ToolsSession::getInstance().openShapeInEditor(*m_tempSvc, SCENE_CLUSTER_EDITOR, createdPath);
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}

	void ClusterEditor::renderControlsWindow()
	{
		if (!m_showControls)
		{
			return;
		}

		ImGui::SetNextWindowSize(ImVec2(450.0f, 380.0f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowPos(ImVec2(viewportLeft() + 24.0f, viewportTop() + 24.0f), ImGuiCond_FirstUseEver);
		if (ImGui::Begin("Cluster Editor - Controls", &m_showControls))
		{
			ImGui::TextWrapped("Edit mode toggle (Tab / Shift+Tab): Dots, Shapes, or Constraints");
			ImGui::BulletText("Select [1] only clicks, hovers, and drags elements matching the active edit mode");
			ImGui::BulletText("  - Dots: click/drag dots or drag empty space to box-select (Shift = multi-select)");
			ImGui::BulletText("  - Shapes: click/drag shapes only");
			ImGui::BulletText("  - Constraints: shown only in this mode; drag sideways to adjust rest distance "
							  "(Shift = fine)");
			ImGui::Separator();
			ImGui::TextWrapped("Left toolbar shows tools for the active mode (1-3, remembered per mode):");
			ImGui::BulletText("Dots: 1 Select, 2 Add Dot, 3 Paint");
			ImGui::BulletText("  - Hold Ctrl while dragging dots (or enable Grid Snap) to resize attached links");
			ImGui::BulletText("Shapes: 1 Select, 2 Add Shape (click to place, drag to move until released)");
			ImGui::BulletText("Constraints: 1 Select, 2 Spring, 3 Distance (click A->B or drag across dots)");
			ImGui::Separator();
			ImGui::BulletText("Delete / Backspace / X: delete selected dot(s), link(s), or shape");
			ImGui::BulletText("P: pin / unpin selected dot(s) (or hovered dot in Dots mode; works during drag)");
			ImGui::BulletText("Ctrl+A: select all dots (Dots mode) or all constraints (Constraints mode)");
			ImGui::BulletText("F: frame cluster in viewport");
			ImGui::BulletText("G: cycle grid snap (Off / Square / Hex)");
			ImGui::BulletText("H: show / hide gizmos");
			ImGui::BulletText("Esc: cancel pick/link/box-select, clear selection, or return to Select");
			ImGui::Separator();
			ImGui::TextWrapped("WASD, right-click drag, or middle-click drag pans the camera; mouse wheel zooms. "
							   "A quick right-click cancels a pending link or binding pick.");
			ImGui::Separator();
			ImGui::BulletText("Ctrl+Z / Ctrl+Shift+Z (or Ctrl+Y): undo / redo");
			ImGui::BulletText("Ctrl+N / Ctrl+O / Ctrl+S: new / open / save .weirdcluster");
			ImGui::BulletText("Space: start / stop physics simulation  |  Q: back to previous editor");
		}
		ImGui::End();
	}

	float ClusterEditor::stiffnessToNormalizedLog(float k)
	{
		const float clamped = (std::clamp)(k, STIFFNESS_MIN, STIFFNESS_MAX);
		const float minLog = std::log10(STIFFNESS_MIN);
		const float maxLog = std::log10(STIFFNESS_MAX);
		return (std::clamp)((std::log10(clamped) - minLog) / (maxLog - minLog), 0.0f, 1.0f);
	}

	ImU32 ClusterEditor::stiffnessToColor(float k, uint8_t alpha)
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

	ImU32 ClusterEditor::materialToImColor(uint16_t materialId, uint8_t alpha) const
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

	void ClusterEditor::renderMaterialsSection()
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

	void ClusterEditor::renderLinksTab()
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
			ImGui::TextDisabled("No links yet. In Constraints mode, use Spring [2] or Distance [3] to connect dots.");
			return;
		}

		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float thirdW = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
		const char* filterLabels[3] = {"All##LinkFilterAll", "Springs##LinkFilterSprings",
									   "Distance##LinkFilterDistance"};
		const LinkFilterMode filterModes[3] = {LinkFilterMode::All, LinkFilterMode::Springs, LinkFilterMode::Distance};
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
		if (ImGui::Button("Sel Shown##LinkSelShown", ImVec2(quarterW, 20.0f)))
		{
			clearBallSelection();
			clearShapeSelection();
			selectLinksByFilter(m_linkFilter);
		}
		ImGui::SameLine();
		if (ImGui::Button("Springs##LinkSelSprings", ImVec2(quarterW, 20.0f)))
		{
			clearBallSelection();
			clearShapeSelection();
			selectLinksByFilter(LinkFilterMode::Springs);
		}
		ImGui::SameLine();
		if (ImGui::Button("Dist##LinkSelDist", ImVec2(quarterW, 20.0f)))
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
		if (ImGui::Button("Clear##LinkSelClear", ImVec2(quarterW, 20.0f)))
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
			const std::string linkName =
				m_tempSvc ? m_tempSvc->names().getEntityName(link.constraintEntity) : std::string{};
			char rowText[128]{};
			if (isDist)
			{
				if (!linkName.empty())
				{
					std::snprintf(rowText, sizeof(rowText), "  %s (%s<->%s)  d=%.2f [D]", linkName.c_str(),
								  labelA.c_str(), labelB.c_str(), link.restDistance);
				}
				else
				{
					std::snprintf(rowText, sizeof(rowText), "  %s<->%s  d=%.2f [D]", labelA.c_str(), labelB.c_str(),
								  link.restDistance);
				}
			}
			else
			{
				char kBuf[16]{};
				formatFloatCompact(kBuf, sizeof(kBuf), k, 4);
				if (!linkName.empty())
				{
					std::snprintf(rowText, sizeof(rowText), "  %s (%s<->%s)  d=%.2f k=%s", linkName.c_str(),
								  labelA.c_str(), labelB.c_str(), link.restDistance, kBuf);
				}
				else
				{
					std::snprintf(rowText, sizeof(rowText), "  %s<->%s  d=%.2f k=%s", labelA.c_str(), labelB.c_str(),
								  link.restDistance, kBuf);
				}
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

	void ClusterEditor::renderWebFileSection()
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

	void ClusterEditor::renderStatsSection()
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

	const char* ClusterEditor::gridModeName() const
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

	void ClusterEditor::renderShapesTab()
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

		if (ImGui::Button("Add .weirdshape...", ImVec2((avail - spacing) * 0.5f, 22.0f)))
		{
			m_cachedCustomShapeEntries =
				Shared::collectProjectCustomShapes(ToolsSession::getInstance().getActiveProjectRoot());
			ImGui::OpenPopup("##AddCustomShapePopup");
		}
		ImGui::SameLine();
		if (ImGui::Button("New .weirdshape...", ImVec2(-1.0f, 22.0f)))
		{
			requestNewCustomShape(false);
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

} // namespace WeirdEngine::Tools
