#include "cluster-editor/ClusterEditor.h"

namespace WeirdEngine::Tools
{
	void ClusterEditor::onStart(Registry& registry, ServiceProvider& services)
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
					if (saved.editTarget >= 0 && saved.editTarget <= static_cast<int>(EditTarget::Constraints))
					{
						m_editTarget = static_cast<EditTarget>(saved.editTarget);
					}
					else
					{
						m_editTarget = EditTarget::Dots;
					}
					for (size_t i = 0; i < m_lastToolPerTarget.size(); ++i)
					{
						const auto target = static_cast<EditTarget>(i);
						const int savedTool = saved.lastToolPerTarget[i];
						if (savedTool >= 0 && savedTool <= static_cast<int>(ToolMode::AddShape) &&
							isToolAllowedForTarget(static_cast<ToolMode>(savedTool), target))
						{
							m_lastToolPerTarget[i] = static_cast<ToolMode>(savedTool);
						}
						else
						{
							m_lastToolPerTarget[i] = ToolMode::Select;
						}
					}
					if (saved.toolMode >= 0 && saved.toolMode <= static_cast<int>(ToolMode::AddShape) &&
						isToolAllowedForTarget(static_cast<ToolMode>(saved.toolMode), m_editTarget))
					{
						m_toolMode = static_cast<ToolMode>(saved.toolMode);
					}
					else
					{
						m_toolMode = m_lastToolPerTarget[static_cast<size_t>(m_editTarget)];
					}
					m_lastToolPerTarget[static_cast<size_t>(m_editTarget)] = m_toolMode;
					if (m_editTarget == EditTarget::Shapes && m_toolMode == ToolMode::AddShape)
					{
						refreshCustomShapeEntries();
					}
					m_grid = static_cast<GridMode>(saved.gridMode);
					m_showGizmos = saved.showGizmos;
					m_addShapeIsCustom = saved.addShapeIsCustom;
					m_selectedAddCustomShapePath = saved.selectedAddCustomShapePath;
					m_selectedMaterial = saved.selectedMaterial;
					m_gravityEnabled = saved.gravityEnabled;
					m_playGravity = saved.playGravity;
					m_playDamping = saved.playDamping;

					if (saved.hasEntities && !saved.tempSessionFilePath.empty() &&
						std::filesystem::exists(saved.tempSessionFilePath))
					{
						loadCluster(saved.tempSessionFilePath, false, true);
					}
					m_nextStableEntityId = (std::max)(m_nextStableEntityId, saved.nextStableEntityId);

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
					auto& camTransform = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
					camTransform.position = m_cameraPosition;
					m_tempRegistry->setComponentDirty(camTransform);
					m_cameraCentered = true;
				}
				break;
			}
		}
	}

	void ClusterEditor::onDestroy(Registry& registry, ServiceProvider& services)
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
		state.cameraPosition = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity()).position;
		state.toolMode = static_cast<int>(m_toolMode);
		state.editTarget = static_cast<int>(m_editTarget);
		for (size_t i = 0; i < m_lastToolPerTarget.size(); ++i)
		{
			state.lastToolPerTarget[i] = static_cast<int>(m_lastToolPerTarget[i]);
		}
		state.gridMode = static_cast<int>(m_grid);
		state.showGizmos = m_showGizmos;
		state.addShapeIsCustom = m_addShapeIsCustom;
		state.selectedAddCustomShapePath = m_selectedAddCustomShapePath;
		state.selectedMaterial = m_selectedMaterial;
		state.gravityEnabled = m_gravityEnabled;
		state.playGravity = m_playGravity;
		state.playDamping = m_playDamping;
		state.nextStableEntityId = m_nextStableEntityId;

		if (state.hasEntities)
		{
			state.tempSessionFilePath = ToolsSession::getClusterTempSessionPath();
			ensureAllStableEntityIds();
			SceneSerializer::save(*this, state.tempSessionFilePath, &m_stableEntityIds);
		}
		else
		{
			state.tempSessionFilePath.clear();
		}
	}

	void ClusterEditor::onUpdate(Registry& registry, ServiceProvider& services)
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
			if (m_editTarget == EditTarget::Dots)
			{
				const Input::KeyCode toolKeys[3] = {Input::Num1, Input::Num2, Input::Num3};
				const ToolMode keyModes[3] = {ToolMode::Select, ToolMode::Add, ToolMode::Paint};
				for (int i = 0; i < 3; ++i)
				{
					if (m_tempSvc->input().getKeyDown(toolKeys[i]))
					{
						setToolMode(keyModes[i]);
					}
				}
			}
			else if (m_editTarget == EditTarget::Shapes)
			{
				const Input::KeyCode toolKeys[2] = {Input::Num1, Input::Num2};
				const ToolMode keyModes[2] = {ToolMode::Select, ToolMode::AddShape};
				for (int i = 0; i < 2; ++i)
				{
					if (m_tempSvc->input().getKeyDown(toolKeys[i]))
					{
						setToolMode(keyModes[i]);
					}
				}
			}
			else if (m_editTarget == EditTarget::Constraints)
			{
				const Input::KeyCode toolKeys[3] = {Input::Num1, Input::Num2, Input::Num3};
				const ToolMode keyModes[3] = {ToolMode::Select, ToolMode::Spring, ToolMode::Distance};
				for (int i = 0; i < 3; ++i)
				{
					if (m_tempSvc->input().getKeyDown(toolKeys[i]))
					{
						setToolMode(keyModes[i]);
					}
				}
			}

			if (m_tempSvc->input().getKeyDown(Input::Tab) && !ImGui::GetIO().KeyAlt && !m_bindingPick.active)
			{
				cycleEditTarget(isShiftHeld() ? -1 : 1);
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
					m_selectedBalls = m_boxSelect.baseBalls;
					m_boxSelect.baseBalls.clear();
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

			if (m_tempSvc->input().getKeyDown(Input::H))
			{
				m_showGizmos = !m_showGizmos;
			}

			if (m_leftAction == LeftAction::None && !m_rotate.dragging && m_tempSvc->input().getKeyDown(Input::X))
			{
				handleDeleteKey();
			}
		}

		if (!wantText && !ImGui::IsAnyItemActive() && m_leftAction == LeftAction::None && !m_rotate.dragging &&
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
		if (m_relax.active)
		{
			stepRelaxation(m_tempSvc->time().deltaTime());
		}
		pruneSelections();
		removeFallenBalls();
	}

	void ClusterEditor::onCustomUI(Registry& registry, ServiceProvider& services)
	{
		m_tempRegistry = &registry;
		m_tempSvc = &services;

		renderMenuBar();
		handleImGuiShortcuts();
		renderModeToolbar();
		renderBottomBar();
		renderSidePanel();
		renderAddShapeWindow();
		renderNewShapeModal();
		renderControlsWindow();
		renderSceneOverlay();
		renderUnsavedChangesModal();
		ToolsSession::updateProjectRunnerUI(!m_unsavedPrompt.isOpenOrPending(), [this](std::function<void()> proceed)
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

	bool ClusterEditor::hasTransform(Entity e) const
	{
		if (m_tempRegistry == nullptr)
		{
			return false;
		}
		auto arr = m_tempRegistry->getComponentArray<Transform>();
		return arr->hasData(e);
	}

	void ClusterEditor::rebuildLinkConstraint(ClusterEditor::DistanceLink& link, ClusterEditor::LinkType newType,
											  float springStiffness)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr || !hasTransform(link.a) || !hasTransform(link.b))
		{
			return;
		}

		const Entity oldConstraintEnt = link.constraintEntity;
		const std::string preservedName = m_tempSvc->names().getEntityName(oldConstraintEnt);
		const std::vector<std::string> preservedTags = m_tempSvc->tags().getTags(oldConstraintEnt);
		if (m_linkModify.draggedConstraint == oldConstraintEnt)
		{
			m_linkModify.draggedConstraint = static_cast<Entity>(-1);
			m_linkModify.hasPendingUndo = false;
		}
		if (m_uiHoveredLink == oldConstraintEnt)
		{
			m_uiHoveredLink = static_cast<Entity>(-1);
		}

		m_tempSvc->names().removeName(oldConstraintEnt);
		m_tempSvc->tags().removeAllTags(oldConstraintEnt);
		releaseStableEntityId(oldConstraintEnt);
		m_tempRegistry->destroyEntity(oldConstraintEnt);
		m_tempRegistry->freeRemovedComponents();

		link.restDistance = (std::max)(link.restDistance, minAllowedLinkDistance(newType));
		Entity constraintEnt =
			createConstraintComponentEntity(link.a, link.b, newType, link.restDistance, springStiffness);
		if (constraintEnt == INVALID_ENTITY)
		{
			return;
		}

		if (!preservedName.empty())
		{
			m_tempSvc->names().setName(constraintEnt, preservedName);
		}
		for (const auto& tag : preservedTags)
		{
			m_tempSvc->tags().addTag(constraintEnt, tag);
		}
		if (m_linkNameEntity == oldConstraintEnt)
		{
			m_linkNameEntity = constraintEnt;
		}
		if (m_nameErrorEntity == oldConstraintEnt)
		{
			m_nameErrorEntity = constraintEnt;
		}

		for (Entity& selected : m_selectedLinkConstraints)
		{
			if (selected == oldConstraintEnt)
			{
				selected = constraintEnt;
			}
		}
		if (m_linkModify.pressedLink == oldConstraintEnt)
		{
			m_linkModify.pressedLink = constraintEnt;
		}

		link.type = newType;
		link.constraintEntity = constraintEnt;
	}

	bool ClusterEditor::isLinkSelected(Entity constraintEntity) const
	{
		if (!isValidEntityId(constraintEntity))
		{
			return false;
		}
		return std::find(m_selectedLinkConstraints.begin(), m_selectedLinkConstraints.end(), constraintEntity) !=
			   m_selectedLinkConstraints.end();
	}

	void ClusterEditor::clearLinkSelection()
	{
		m_selectedLinkConstraints.clear();
		m_syncedLinkPrimary = static_cast<Entity>(-1);
		m_syncedLinkSelCount = 0;
		m_linkNameEntity = INVALID_ENTITY;
		m_linkNameBuf[0] = '\0';
	}

	bool ClusterEditor::isBallSelected(Entity e) const
	{
		if (!isValidEntityId(e))
		{
			return false;
		}
		return std::find(m_selectedBalls.begin(), m_selectedBalls.end(), e) != m_selectedBalls.end();
	}

	Entity ClusterEditor::primarySelectedBall() const
	{
		return m_selectedBalls.empty() ? static_cast<Entity>(-1) : m_selectedBalls.front();
	}

	bool ClusterEditor::hasAnySelection() const
	{
		return !m_selectedBalls.empty() || !m_selectedLinkConstraints.empty() || isValidEntityId(m_selectedShape);
	}

	void ClusterEditor::requestSideTab(ClusterEditor::SideTab tab)
	{
		m_requestedSideTab = static_cast<int>(tab);
	}

	void ClusterEditor::clearBallSelection()
	{
		m_selectedBalls.clear();
		m_tagBufferEntity = static_cast<Entity>(-1);
		m_tagBuf[0] = '\0';
		m_newTagBuf[0] = '\0';
	}

	void ClusterEditor::clearShapeSelection()
	{
		m_selectedShape = INVALID_ENTITY;
		m_shapeNameEntity = INVALID_ENTITY;
	}

	void ClusterEditor::clearAllSelection()
	{
		clearBallSelection();
		clearLinkSelection();
		clearShapeSelection();
	}

	void ClusterEditor::selectSingleBall(Entity e)
	{
		if (isValidEntityId(e) && hasTransform(e))
		{
			setEditTarget(EditTarget::Dots, false);
		}
		clearLinkSelection();
		clearShapeSelection();
		clearBallSelection();
		if (isValidEntityId(e) && hasTransform(e))
		{
			m_selectedBalls.push_back(e);
		}
	}

	void ClusterEditor::toggleBallSelection(Entity e)
	{
		if (!isValidEntityId(e) || !hasTransform(e))
		{
			return;
		}
		setEditTarget(EditTarget::Dots, false);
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

	void ClusterEditor::selectAllBalls()
	{
		setEditTarget(EditTarget::Dots);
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

	void ClusterEditor::selectShape(Entity shapeEnt)
	{
		if (isValidEntityId(shapeEnt))
		{
			setEditTarget(EditTarget::Shapes);
		}
		clearBallSelection();
		clearLinkSelection();
		m_selectedShape = shapeEnt;
		m_shapeNameEntity = INVALID_ENTITY;
	}

	void ClusterEditor::selectSingleLink(Entity constraintEntity)
	{
		if (isValidEntityId(constraintEntity) && findLinkByConstraint(constraintEntity) != nullptr)
		{
			setEditTarget(EditTarget::Constraints);
		}
		clearBallSelection();
		clearShapeSelection();
		clearLinkSelection();
		if (isValidEntityId(constraintEntity) && findLinkByConstraint(constraintEntity) != nullptr)
		{
			m_selectedLinkConstraints.push_back(constraintEntity);
		}
	}

	void ClusterEditor::toggleLinkSelection(Entity constraintEntity)
	{
		if (!isValidEntityId(constraintEntity))
		{
			return;
		}
		if (findLinkByConstraint(constraintEntity) != nullptr)
		{
			setEditTarget(EditTarget::Constraints);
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

	void ClusterEditor::pruneSelections()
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

	void ClusterEditor::deleteSelectedBalls()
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

	void ClusterEditor::pruneLinkSelection()
	{
		m_selectedLinkConstraints.erase(
			std::remove_if(m_selectedLinkConstraints.begin(), m_selectedLinkConstraints.end(), [this](Entity ent)
						   { return !isValidEntityId(ent) || findLinkByConstraint(ent) == nullptr; }),
			m_selectedLinkConstraints.end());
	}

	std::vector<size_t> ClusterEditor::collectSelectedLinkIndices()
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

	void ClusterEditor::selectLinksByFilter(ClusterEditor::LinkFilterMode filter)
	{
		setEditTarget(EditTarget::Constraints);
		clearLinkSelection();
		for (const DistanceLink& link : m_links)
		{
			if (filter == LinkFilterMode::All || (filter == LinkFilterMode::Springs && link.type == LinkType::Spring) ||
				(filter == LinkFilterMode::Distance && link.type == LinkType::Distance))
			{
				m_selectedLinkConstraints.push_back(link.constraintEntity);
			}
		}
	}

	void ClusterEditor::selectSpringsBySimilarStiffness(float referenceK)
	{
		setEditTarget(EditTarget::Constraints);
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

	void ClusterEditor::deleteSelectedLinks()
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

	void ClusterEditor::focusCameraOn(vec2 worldCenter, float distanceZ)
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
		const float viewCenterX = viewportLeft() + viewportWidth() * 0.5f;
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

	void ClusterEditor::centerCameraOnSceneView()
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}
		const auto& camTransform = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		focusCameraOn(vec2(0.0f), camTransform.position.z);
	}

	void ClusterEditor::frameCluster()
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

	ClusterEditor::ClusterSnapshotState ClusterEditor::captureClusterState() const
	{
		ClusterSnapshotState s;
		s.balls = m_balls;
		s.links = m_links;
		s.shapes = m_shapes;
		s.selectedBalls = m_selectedBalls;
		s.selectedShape = m_selectedShape;
		s.stableEntityIds = m_stableEntityIds;
		s.nextStableEntityId = m_nextStableEntityId;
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
			for (const auto& link : m_links)
			{
				if (m_tempSvc->names().hasName(link.constraintEntity))
				{
					s.names[link.constraintEntity] = m_tempSvc->names().getEntityName(link.constraintEntity);
				}
				const auto& tags = m_tempSvc->tags().getTags(link.constraintEntity);
				if (!tags.empty())
				{
					s.tags[link.constraintEntity] = tags;
				}
			}
		}
		return s;
	}

	void ClusterEditor::applyClusterState(const ClusterEditor::ClusterSnapshotState& s)
	{
		m_balls = s.balls;
		m_links = s.links;
		m_shapes = s.shapes;
		m_selectedBalls = s.selectedBalls;
		m_selectedShape = s.selectedShape;
		m_stableEntityIds = s.stableEntityIds;
		m_nextStableEntityId = (std::max)(m_nextStableEntityId, s.nextStableEntityId);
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
		m_ballDrag.balls.clear();
		m_shapeDrag.shape = INVALID_ENTITY;
		m_shapeDrag.boundHint = false;
		m_boxSelect.baseBalls.clear();
		m_constraintStartBall = static_cast<Entity>(-1);
		m_linkModify.draggedConstraint = static_cast<Entity>(-1);
		m_linkModify.pressPending = false;
		m_linkModify.dragActive = false;
		m_linkModify.pressedLink = static_cast<Entity>(-1);
		m_ballDrag.hasPendingUndo = false;
		m_ballDrag.resizedLinks = false;
		m_shapeDrag.hasPendingUndo = false;
		m_linkModify.hasPendingUndo = false;
		m_hasUiDragUndo = false;
		m_paint.changedAny = false;
		m_hasPendingCustomShapePos = false;
		m_pickCustomShapeForAddTool = false;
		resetRotateDragState();
		pruneSelections();
	}

	void ClusterEditor::toggleSimulation()
	{
		setSimulation(!m_isSimulating);
	}

	void ClusterEditor::setSimulation(bool enable)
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
				for (const auto& entry : m_ballDrag.balls)
				{
					if (m_tempRegistry != nullptr && m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
					{
						auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
						rb.isFixed = entry.keepFixed;
						m_tempRegistry->setComponentDirty(rb);
					}
				}
				m_ballDrag.balls.clear();
			}
			m_leftAction = LeftAction::None;
			m_shapeDrag.shape = INVALID_ENTITY;
			m_shapeDrag.boundHint = false;
			m_boxSelect.baseBalls.clear();
			m_constraintStartBall = static_cast<Entity>(-1);
			m_linkModify.draggedConstraint = static_cast<Entity>(-1);
			m_linkModify.pressPending = false;
			m_linkModify.dragActive = false;
			m_linkModify.pressedLink = static_cast<Entity>(-1);
			m_bindingPick = {};
			m_hasPendingCustomShapePos = false;
			m_pickCustomShapeForAddTool = false;
			m_ballDrag.hasPendingUndo = false;
			m_ballDrag.resizedLinks = false;
			m_shapeDrag.hasPendingUndo = false;
			m_linkModify.hasPendingUndo = false;
			m_hasUiDragUndo = false;
			m_paint.changedAny = false;
			resetRotateDragState();

			if (m_relax.active)
			{
				m_relax.active = false;
				m_relax.velocities.clear();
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

	void ClusterEditor::takeManualSnapshot()
	{
		if (m_tempSvc == nullptr)
		{
			return;
		}
		m_manualSnapshot = captureClusterState();
		m_tempSvc->serialization().saveSnapshot("dev.weirdsnap");
		m_hasManualSnapshot = true;
	}

	void ClusterEditor::restoreManualSnapshot()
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

	bool ClusterEditor::canUndo() const
	{
		return !m_isSimulating && m_undoHistory.canUndo();
	}

	bool ClusterEditor::canRedo() const
	{
		return !m_isSimulating && m_undoHistory.canRedo();
	}

	void ClusterEditor::clearUndoHistory()
	{
		m_undoHistory.clear();
		m_ballDrag.hasPendingUndo = false;
		m_ballDrag.resizedLinks = false;
		m_linkModify.hasPendingUndo = false;
		m_hasUiDragUndo = false;
		resetRotateDragState();
	}

	ClusterEditor::ClusterUndoState ClusterEditor::captureUndoState() const
	{
		ClusterUndoState state;
		if (m_tempRegistry == nullptr)
		{
			return state;
		}

		const_cast<ClusterEditor*>(this)->ensureAllStableEntityIds();
		state.sceneJson =
			SceneSerializer::serializeToJson(*const_cast<ClusterEditor*>(this), m_currentFilePath, &m_stableEntityIds);
		state.sceneJson.erase("camera");
		state.sceneJson.erase("materials2D");
		state.sceneJson.erase("background");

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

	void ClusterEditor::commitUndoState(const ClusterEditor::ClusterUndoState& snapshot)
	{
		if (m_isSimulating)
		{
			return;
		}
		m_undoHistory.push(snapshot);
	}

	void ClusterEditor::pushUndoState()
	{
		if (m_isSimulating || m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}
		commitUndoState(captureUndoState());
	}

	void ClusterEditor::undo()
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

	void ClusterEditor::redo()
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

	Entity ClusterEditor::createBallEntity(vec2 pos, unsigned int materialId, bool isFixed)
	{
		Entity e = m_tempRegistry->createEntity();
		if (e == INVALID_ENTITY)
		{
			return INVALID_ENTITY;
		}
		assignStableEntityId(e);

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

	Entity ClusterEditor::createConstraintComponentEntity(Entity a, Entity b, ClusterEditor::LinkType type,
														  float restDistance, float stiffness)
	{
		Entity constraintEnt = m_tempRegistry->createEntity();
		if (constraintEnt == INVALID_ENTITY)
		{
			return INVALID_ENTITY;
		}
		assignStableEntityId(constraintEnt);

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

	void ClusterEditor::applyUndoState(const ClusterEditor::ClusterUndoState& state)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}

		m_relax.active = false;
		m_relax.stable = false;
		m_relax.velocities.clear();

		m_leftAction = LeftAction::None;
		m_ballDrag.balls.clear();
		m_shapeDrag.shape = INVALID_ENTITY;
		m_shapeDrag.boundHint = false;
		m_boxSelect.baseBalls.clear();
		m_constraintStartBall = static_cast<Entity>(-1);
		m_linkModify.draggedConstraint = static_cast<Entity>(-1);
		m_uiHoveredLink = static_cast<Entity>(-1);
		m_uiHoveredShape = INVALID_ENTITY;
		m_linkModify.pressPending = false;
		m_linkModify.dragActive = false;
		m_linkModify.pressedLink = static_cast<Entity>(-1);
		m_ballDrag.hasPendingUndo = false;
		m_ballDrag.resizedLinks = false;
		m_shapeDrag.hasPendingUndo = false;
		m_linkModify.hasPendingUndo = false;
		m_hasUiDragUndo = false;
		m_paint.changedAny = false;
		m_bindingPick = {};
		resetRotateDragState();
		clearAllSelection();

		destroyClusterEntities();

		std::unordered_map<Entity, Entity> restoredSourceIds;
		if (!state.sceneJson.is_null() && state.sceneJson.is_object())
		{
			std::vector<Entity> loadedEntities;
			SceneSerializer::loadFromJson(*this, state.sceneJson, m_currentFilePath, nullptr, false, &loadedEntities,
										  &restoredSourceIds);
		}

		rebuildTrackedEntitiesFromRegistry();
		syncStableEntityIdsFromLoaded(restoredSourceIds, false);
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
		m_shapeNameEntity = INVALID_ENTITY;
		m_linkNameEntity = INVALID_ENTITY;
		m_nameErrorEntity = INVALID_ENTITY;
		m_nameErrorMsg.clear();

		if (state.selectedShapeIndex >= 0 && static_cast<size_t>(state.selectedShapeIndex) < m_shapes.size())
		{
			m_selectedShape = m_shapes[static_cast<size_t>(state.selectedShapeIndex)];
			m_shapeNameEntity = INVALID_ENTITY;
		}

		if (!m_selectedBalls.empty())
		{
			setEditTarget(EditTarget::Dots);
		}
		else if (!m_selectedLinkConstraints.empty())
		{
			setEditTarget(EditTarget::Constraints);
		}
		else if (isValidEntityId(m_selectedShape))
		{
			setEditTarget(EditTarget::Shapes);
		}
	}

	void ClusterEditor::applyGravitySettings()
	{
		if (m_isSimulating && m_tempSvc != nullptr)
		{
			m_tempSvc->physics().setGravity(m_gravityEnabled ? m_playGravity : 0.0f);
		}
	}

	void ClusterEditor::applyLinkDistance(ClusterEditor::DistanceLink& link)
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

	bool ClusterEditor::resizeLinkToCurrentDistance(ClusterEditor::DistanceLink& link)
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

	void ClusterEditor::resizeLinksForBall(Entity ball, const std::unordered_set<Entity>* ignoreOtherSet)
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
				for (const auto& entry : m_ballDrag.balls)
				{
					if (entry.entity == ball)
					{
						m_ballDrag.resizedLinks = true;
						break;
					}
				}
			}
		}
	}

	void ClusterEditor::removeLinkAt(size_t index)
	{
		if (index >= m_links.size() || m_tempRegistry == nullptr)
		{
			return;
		}

		DistanceLink& link = m_links[index];
		if (m_linkModify.draggedConstraint == link.constraintEntity)
		{
			m_linkModify.draggedConstraint = static_cast<Entity>(-1);
			m_linkModify.hasPendingUndo = false;
		}
		if (m_linkModify.pressedLink == link.constraintEntity)
		{
			m_linkModify.pressedLink = static_cast<Entity>(-1);
			m_linkModify.pressPending = false;
			m_linkModify.dragActive = false;
		}
		if (m_uiHoveredLink == link.constraintEntity)
		{
			m_uiHoveredLink = static_cast<Entity>(-1);
		}
		m_selectedLinkConstraints.erase(
			std::remove(m_selectedLinkConstraints.begin(), m_selectedLinkConstraints.end(), link.constraintEntity),
			m_selectedLinkConstraints.end());

		Entity constraintEnt = link.constraintEntity;

		if (m_tempSvc)
		{
			m_tempSvc->names().removeName(constraintEnt);
			m_tempSvc->tags().removeAllTags(constraintEnt);
		}
		if (m_linkNameEntity == constraintEnt)
		{
			m_linkNameEntity = INVALID_ENTITY;
		}
		if (m_nameErrorEntity == constraintEnt)
		{
			m_nameErrorEntity = INVALID_ENTITY;
			m_nameErrorMsg.clear();
		}
		releaseStableEntityId(constraintEnt);
		m_tempRegistry->destroyEntity(constraintEnt);
		m_links.erase(m_links.begin() + static_cast<std::ptrdiff_t>(index));
	}

	void ClusterEditor::removeBall(Entity e)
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
					releaseStableEntityId(dcEnt);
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
					releaseStableEntityId(spEnt);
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
		m_balls.erase(std::remove_if(m_balls.begin(), m_balls.end(), [e](const BallInfo& b) { return b.entity == e; }),
					  m_balls.end());

		// 5. Clean up state references
		m_ballDrag.balls.erase(std::remove_if(m_ballDrag.balls.begin(), m_ballDrag.balls.end(),
											  [e](const DraggedBallEntry& d) { return d.entity == e; }),
							   m_ballDrag.balls.end());
		if (m_leftAction == LeftAction::DragBalls && m_ballDrag.balls.empty())
		{
			m_leftAction = LeftAction::None;
			m_ballDrag.hasPendingUndo = false;
			m_ballDrag.resizedLinks = false;
		}
		if (m_constraintStartBall == e)
		{
			m_constraintStartBall = static_cast<Entity>(-1);
		}
		m_selectedBalls.erase(std::remove(m_selectedBalls.begin(), m_selectedBalls.end(), e), m_selectedBalls.end());
		if (m_tagBufferEntity == e)
		{
			m_tagBufferEntity = static_cast<Entity>(-1);
		}
		m_relax.velocities.erase(e);

		// 6. Destroy ball entity in registry and flush deferred ECS removals
		releaseStableEntityId(e);
		m_tempRegistry->destroyEntity(e);
		m_tempRegistry->freeRemovedComponents();

		// 7. Refresh simulation IDs in m_balls and m_links (due to particle swap in Simulation2D)
		refreshSimulationIds();
	}

	void ClusterEditor::removeFallenBalls()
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

	void ClusterEditor::spawnBallAt(vec2 worldPos)
	{
		pushUndoState();

		const vec2 world = computeNonOverlappingPlacement(worldPos, worldPos, static_cast<Entity>(-1));
		createBallEntity(world, static_cast<unsigned int>(m_selectedMaterial), false);
	}

	void ClusterEditor::spawnBallAtMouse()
	{
		spawnBallAt(getMouseWorldPosition());
	}

	bool ClusterEditor::linkExists(Entity a, Entity b)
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

	void ClusterEditor::addConstraintLink(Entity a, Entity b, ClusterEditor::LinkType type)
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

	void ClusterEditor::removeConstraintLink(Entity a, Entity b)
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

	ClusterEditor::DistanceLink* ClusterEditor::findLinkByConstraint(Entity constraintEntity)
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

	SimulationID ClusterEditor::getSimulationId(Entity e)
	{
		if (e != static_cast<Entity>(-1) && m_tempRegistry && m_tempRegistry->hasComponent<RigidBody2D>(e))
		{
			return m_tempRegistry->getComponent<RigidBody2D>(e).simulationId;
		}
		return INVALID_SIMULATION_ID;
	}

	void ClusterEditor::refreshSimulationIds()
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

	void ClusterEditor::setToolMode(ClusterEditor::ToolMode mode)
	{
		if (!isToolAllowedForTarget(mode, m_editTarget))
		{
			setEditTarget(defaultTargetForTool(mode), false);
		}

		m_lastToolPerTarget[static_cast<size_t>(m_editTarget)] = mode;
		if (m_toolMode == mode)
		{
			return;
		}
		m_toolMode = mode;
		if (m_editTarget == EditTarget::Shapes && m_toolMode == ToolMode::AddShape)
		{
			refreshCustomShapeEntries();
		}
		m_leftAction = LeftAction::None;
		m_ballDrag.reset();
		m_shapeDrag.reset();
		m_boxSelect.reset();
		m_paint.reset();
		m_constraintStartBall = static_cast<Entity>(-1);
		m_constraintDragActive = false;
		m_constraintDragChained = false;
		m_linkModify.reset();
	}

	void ClusterEditor::setEditTarget(ClusterEditor::EditTarget target, bool restoreTool)
	{
		if (m_editTarget != target)
		{
			if (isToolAllowedForTarget(m_toolMode, m_editTarget))
			{
				m_lastToolPerTarget[static_cast<size_t>(m_editTarget)] = m_toolMode;
			}

			m_editTarget = target;
			m_leftAction = LeftAction::None;
			m_ballDrag.reset();
			m_shapeDrag.reset();
			m_boxSelect.reset();
			m_paint.reset();
			m_constraintStartBall = static_cast<Entity>(-1);
			m_constraintDragActive = false;
			m_constraintDragChained = false;
			m_linkModify.reset();

			switch (target)
			{
				case EditTarget::Dots:
					clearLinkSelection();
					clearShapeSelection();
					break;
				case EditTarget::Shapes:
					clearBallSelection();
					clearLinkSelection();
					break;
				case EditTarget::Constraints:
					clearBallSelection();
					clearShapeSelection();
					break;
			}
		}

		if (restoreTool)
		{
			ToolMode savedTool = m_lastToolPerTarget[static_cast<size_t>(target)];
			if (!isToolAllowedForTarget(savedTool, target))
			{
				savedTool = ToolMode::Select;
				m_lastToolPerTarget[static_cast<size_t>(target)] = savedTool;
			}
			m_toolMode = savedTool;
		}
		else if (!isToolAllowedForTarget(m_toolMode, target))
		{
			m_toolMode = ToolMode::Select;
		}
		if (m_editTarget == EditTarget::Shapes && m_toolMode == ToolMode::AddShape)
		{
			refreshCustomShapeEntries();
		}
	}

	bool ClusterEditor::isToolAllowedForTarget(ClusterEditor::ToolMode mode, ClusterEditor::EditTarget target)
	{
		switch (target)
		{
			case EditTarget::Dots:
				return mode == ToolMode::Select || mode == ToolMode::Add || mode == ToolMode::Paint;
			case EditTarget::Shapes:
				return mode == ToolMode::Select || mode == ToolMode::AddShape;
			case EditTarget::Constraints:
				return mode == ToolMode::Select || mode == ToolMode::Spring || mode == ToolMode::Distance;
		}
		return mode == ToolMode::Select;
	}

	ClusterEditor::EditTarget ClusterEditor::defaultTargetForTool(ClusterEditor::ToolMode mode)
	{
		switch (mode)
		{
			case ToolMode::Spring:
			case ToolMode::Distance:
				return EditTarget::Constraints;
			case ToolMode::AddShape:
				return EditTarget::Shapes;
			case ToolMode::Add:
			case ToolMode::Paint:
			case ToolMode::Select:
				return EditTarget::Dots;
		}
		return EditTarget::Dots;
	}

	void ClusterEditor::cycleEditTarget(int step)
	{
		constexpr int kCount = 3;
		const int current = static_cast<int>(m_editTarget);
		const int next = ((current + step) % kCount + kCount) % kCount;
		setEditTarget(static_cast<EditTarget>(next));
	}

	const char* ClusterEditor::editTargetName(ClusterEditor::EditTarget target)
	{
		switch (target)
		{
			case EditTarget::Dots:
				return "Dots";
			case EditTarget::Shapes:
				return "Shapes";
			case EditTarget::Constraints:
				return "Constraints";
		}
		return "Dots";
	}

	Entity ClusterEditor::addBuiltinShape(ShapeId shapeType, const vec2* spawnPos, bool recordUndo)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return INVALID_ENTITY;
		}
		if (recordUndo)
		{
			pushUndoState();
		}

		const vec2 center = (spawnPos != nullptr) ? *spawnPos : computeBallCentroid();
		Entity e = m_tempRegistry->createEntity();
		if (e == INVALID_ENTITY)
		{
			return INVALID_ENTITY;
		}
		assignStableEntityId(e);

		auto& s = m_tempRegistry->addComponent<Shape>(e);
		s.distanceFieldId = shapeType;
		s.combination = CombinationType::Addition;
		s.hasCollisions = false; // Visual-only by default; PBD handles cluster dynamics
		s.layer = 0;
		s.order = nextShapeOrderForLayer(0);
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

	int32_t ClusterEditor::nextShapeOrderForLayer(uint16_t layer) const
	{
		int32_t maxOrder = -1;
		for (Entity other : m_shapes)
		{
			if (m_tempRegistry && m_tempRegistry->hasComponent<Shape>(other))
			{
				const auto& os = m_tempRegistry->getComponent<Shape>(other);
				if (os.layer == layer)
				{
					maxOrder = (std::max)(maxOrder, os.order);
				}
			}
		}
		return maxOrder + 1;
	}

	Entity ClusterEditor::addCustomShape(const std::string& path, const vec2* spawnPos, bool recordUndo)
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

		if (recordUndo)
		{
			pushUndoState();
		}

		Entity e = m_tempRegistry->createEntity();
		if (e == INVALID_ENTITY)
		{
			return INVALID_ENTITY;
		}
		assignStableEntityId(e);

		auto& s = m_tempRegistry->addComponent<Shape>(e);
		s.distanceFieldId = id;
		s.combination = CombinationType::Addition;
		s.hasCollisions = false;
		s.layer = 0;
		s.order = nextShapeOrderForLayer(0);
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

	void ClusterEditor::removeShapeEntity(Entity e)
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
		// Clear any shape parameter bindings pointing at this shape so recycled entity IDs cannot hijack them
		ShapeBindingSystem::clearReferencesToEntity(*m_tempRegistry, e);
		releaseStableEntityId(e);
		m_tempRegistry->destroyEntity(e);
		m_tempRegistry->freeRemovedComponents();
		m_tempSvc->render().forceShaderRefresh2D();
	}

	void ClusterEditor::onEntityShapeCollision(Registry& registry, ServiceProvider& services,
											   WeirdEngine::EntityShapeCollisionEvent& event)
	{
		m_tempRegistry = &registry;
		m_tempSvc = &services;
	}

	void ClusterEditor::setBallDotRenderer(Entity e, bool enabled, bool recordUndo)
	{
		if (m_tempRegistry == nullptr || !isValidEntityId(e) || !m_tempRegistry->isEntityAlive(e))
		{
			return;
		}

		if (enabled)
		{
			if (!m_tempRegistry->hasComponent<Dot>(e))
			{
				if (recordUndo)
				{
					pushUndoState();
				}
				auto& dot = m_tempRegistry->addComponent<Dot>(e);
				dot.isStatic = false;
				dot.materialId = static_cast<unsigned int>((std::clamp)(m_selectedMaterial, 0, 15));
				m_tempRegistry->setComponentDirty(dot);
			}
		}
		else if (m_tempRegistry->hasComponent<Dot>(e))
		{
			if (recordUndo)
			{
				pushUndoState();
			}
			m_tempRegistry->getComponentManager<Dot>()->removeData(e);
			if (recordUndo)
			{
				m_tempRegistry->freeRemovedComponents();
			}
		}
	}

	void ClusterEditor::setSelectedBallsDotRenderer(bool enabled)
	{
		if (m_tempRegistry == nullptr || m_selectedBalls.empty())
		{
			return;
		}

		bool anyChange = false;
		for (Entity e : m_selectedBalls)
		{
			if (isValidEntityId(e) && m_tempRegistry->isEntityAlive(e) &&
				m_tempRegistry->hasComponent<Dot>(e) != enabled)
			{
				anyChange = true;
				break;
			}
		}
		if (!anyChange)
		{
			return;
		}

		pushUndoState();
		for (Entity e : m_selectedBalls)
		{
			setBallDotRenderer(e, enabled, false);
		}
		if (!enabled)
		{
			m_tempRegistry->freeRemovedComponents();
		}
	}

	void ClusterEditor::setAllBallsDotRenderer(bool enabled)
	{
		if (m_tempRegistry == nullptr || m_balls.empty())
		{
			return;
		}

		bool anyChange = false;
		for (const auto& b : m_balls)
		{
			if (isValidEntityId(b.entity) && m_tempRegistry->isEntityAlive(b.entity) &&
				m_tempRegistry->hasComponent<Dot>(b.entity) != enabled)
			{
				anyChange = true;
				break;
			}
		}
		if (!anyChange)
		{
			return;
		}

		pushUndoState();
		for (const auto& b : m_balls)
		{
			setBallDotRenderer(b.entity, enabled, false);
		}
		if (!enabled)
		{
			m_tempRegistry->freeRemovedComponents();
		}
	}

} // namespace WeirdEngine::Tools
