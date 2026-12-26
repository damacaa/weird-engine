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

	void ClusterEditor::renderModeToolbar()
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

	void ClusterEditor::renderBottomBar()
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

	void ClusterEditor::renderClustersSection()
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

	void ClusterEditor::renderEmptyInspector()
	{
		ImGui::Spacing();
		ImGui::TextDisabled("Nothing selected");
		ImGui::Separator();
		ImGui::TextWrapped(
			"Use Select [1] to click dots, links, or shapes. Drag empty space to box-select dots, and press "
			"Delete / Backspace / X to remove the selection.");
		ImGui::Spacing();
		ImGui::TextDisabled("Dots: %zu   Links: %zu   Shapes: %zu", m_balls.size(), m_links.size(), m_shapes.size());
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

		// Frame the interactive viewport between top/bottom toolbars and the right panel.
		ImGui::GetForegroundDrawList()->AddRect(ImVec2(1.0f, viewportTop() + 1.0f),
												ImVec2(viewportWidth() - 1.0f, viewportBottom() - 1.0f),
												IM_COL32(60, 60, 66, 255));
	}

	void ClusterEditor::renderViewportContextMenu()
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

	void ClusterEditor::renderControlsWindow()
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

	void ClusterEditor::formatFloatCompact(char* buf, size_t bufSize, float value, int maxDecimals)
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

	float ClusterEditor::getLinkStiffness(const ClusterEditor::DistanceLink& link) const
	{
		if (link.type == LinkType::Spring && m_tempRegistry != nullptr &&
			m_tempRegistry->hasComponent<Spring>(link.constraintEntity))
		{
			return m_tempRegistry->getComponent<Spring>(link.constraintEntity).stiffness;
		}
		return SPRING_STIFFNESS;
	}

	float ClusterEditor::getLinkCurrentDistance(const ClusterEditor::DistanceLink& link) const
	{
		if (m_tempRegistry == nullptr || !hasTransform(link.a) || !hasTransform(link.b))
		{
			return link.restDistance;
		}
		const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
		const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
		return glm::length(vec2(tb.position.x - ta.position.x, tb.position.y - ta.position.y));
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

	std::string ClusterEditor::ballLabel(Entity entity, SimulationID simId) const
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

	void ClusterEditor::renderSelectedBallsInspector()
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
		const bool applyName = ImGui::Button("Apply Name", ImVec2(buttonWidth, 0.0f)) || submittedName || blurredName;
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
		const bool submittedTag = ImGui::InputTextWithHint("##newTag", "add tag...", m_newTagBuf, sizeof(m_newTagBuf),
														   ImGuiInputTextFlags_EnterReturnsTrue);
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

	void ClusterEditor::renderSelectedLinkInspector()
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
			if (ImGui::SliderFloat("##selKLog", &sliderK, STIFFNESS_MIN, STIFFNESS_MAX, kUniform ? "%.4f" : "~ %.4f",
								   ImGuiSliderFlags_Logarithmic))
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
			ImGui::TextDisabled("No links yet. Use Spring [3] or Distance [4] to connect dots.");
			return;
		}

		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float thirdW = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
		const char* filterLabels[3] = {"All", "Springs", "Distance"};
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

	std::string ClusterEditor::formatBallLabel(Entity e) const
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

	void ClusterEditor::renderSelectedShapeInspector()
	{
		if (!isValidEntityId(m_selectedShape) || !m_tempRegistry->isEntityAlive(m_selectedShape) ||
			!m_tempRegistry->hasComponent<Shape>(m_selectedShape))
		{
			return;
		}
		if (m_shapeNameEntity != m_selectedShape)
		{
			m_shapeNameEntity = m_selectedShape;
			const std::string curName =
				m_tempSvc->names().hasName(m_selectedShape) ? m_tempSvc->names().getEntityName(m_selectedShape) : "";
			std::snprintf(m_shapeNameBuf, sizeof(m_shapeNameBuf), "%s", curName.c_str());
		}
		const bool submittedShapeName = ImGui::InputText("Local Name##ShapeName", m_shapeNameBuf,
														 sizeof(m_shapeNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
		if (submittedShapeName || ImGui::IsItemDeactivatedAfterEdit())
		{
			const std::string newName(m_shapeNameBuf);
			const std::string oldName =
				m_tempSvc->names().hasName(m_selectedShape) ? m_tempSvc->names().getEntityName(m_selectedShape) : "";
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

		Shared::renderShapeInspector(m_selectedShape, *m_tempRegistry, *m_tempSvc, m_tempSvc->render().getContext2D(),
									 m_shapeInspectorState, shapeCb);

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

} // namespace WeirdEngine::Tools
