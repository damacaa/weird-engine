#include "cluster-editor/ClusterEditor.h"

namespace WeirdEngine::Tools
{
	void ClusterEditor::syncResourceBasePath(const std::string& hintFilePath)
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

	void ClusterEditor::rebuildShapesOrder()
	{
		if (m_tempRegistry == nullptr)
		{
			return;
		}
		std::stable_sort(m_shapes.begin(), m_shapes.end(),
						 [&](Entity a, Entity b)
						 {
							 const bool ha = m_tempRegistry->isEntityAlive(a) && m_tempRegistry->hasComponent<Shape>(a);
							 const bool hb = m_tempRegistry->isEntityAlive(b) && m_tempRegistry->hasComponent<Shape>(b);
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

	void ClusterEditor::rebuildTrackedEntitiesFromRegistry()
	{
		m_balls.clear();
		m_links.clear();
		m_shapes.clear();
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}
		const Entity camEntity = m_tempSvc->render().getCameraEntity();
		auto isEditorInternal = [&](Entity e)
		{ return e == camEntity || !m_tempRegistry->isEntityAlive(e) || m_tempSvc->serialization().isBlacklisted(e); };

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

	void ClusterEditor::destroyClusterEntities()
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

	void ClusterEditor::clearCluster()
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

	bool ClusterEditor::isClusterDirty() const
	{
		return m_undoHistory.isDirty();
	}

	void ClusterEditor::markClusterClean()
	{
		m_undoHistory.markClean();
	}

	void ClusterEditor::confirmIfDirty(std::function<void()> action)
	{
		std::string docName = !m_currentFilePath.empty() ? std::filesystem::path(m_currentFilePath).filename().string()
														 : currentFileName();
		m_unsavedPrompt.request(isClusterDirty(), std::move(docName), std::move(action));
	}

	void ClusterEditor::confirmLeaveCluster(std::function<void()> proceed)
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

	void ClusterEditor::saveBeforeProceed(std::function<void()> proceed)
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

	void ClusterEditor::requestNewCluster()
	{
		confirmIfDirty(
			[this]()
			{
				clearCluster();
				clearUndoHistory();
				markClusterClean();
			});
	}

	void ClusterEditor::requestOpenLoadFileDialog()
	{
		confirmIfDirty([this]() { openLoadFileDialog(); });
	}

	void ClusterEditor::requestLoadCluster(const std::string& path, bool addToRecent)
	{
		confirmIfDirty([this, path, addToRecent]() { loadCluster(path, addToRecent); });
	}

	void ClusterEditor::renderUnsavedChangesModal()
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

	void ClusterEditor::saveCluster()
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

	void ClusterEditor::saveClusterTo(const std::string& path)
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

	std::string ClusterEditor::getDefaultDialogDirectory() const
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

	void ClusterEditor::openLoadFileDialog()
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

	void ClusterEditor::openSaveFileDialog()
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

	void ClusterEditor::openCustomShapeDialog()
	{
#ifndef __EMSCRIPTEN__
		static SDL_DialogFileFilter filters[1] = {{"Weird Shape (*.weirdshape)", "weirdshape"}};
		std::string defaultLoc = getDefaultDialogDirectory();
		SDL_ShowOpenFileDialog(onOpenCustomShapeCallback, this, nullptr, filters, 1,
							   defaultLoc.empty() ? nullptr : defaultLoc.c_str(), false);
#endif
	}

	void ClusterEditor::pollFileActions()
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
			if (isValidEntityId(created) && m_activeSideTab != SideTab::Inspector && m_activeSideTab != SideTab::Shapes)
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
	void SDLCALL ClusterEditor::onOpenCustomShapeCallback(void* userdata, const char* const* filelist, int filter)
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

	void SDLCALL ClusterEditor::onOpenFileCallback(void* userdata, const char* const* filelist, int filter)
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

	void SDLCALL ClusterEditor::onSaveFileCallback(void* userdata, const char* const* filelist, int filter)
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
	std::string ClusterEditor::currentFileName() const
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

	void ClusterEditor::saveClusterFromName()
	{
		saveClusterTo(m_tempSvc->resources().assetPath("Organisms/") + currentFileName());
	}

	void ClusterEditor::loadClusterFromName()
	{
		// Only used by the Emscripten file fallback; keep it referenced everywhere
		// to avoid dead-code surprises when building for the web.
		const std::string path = m_tempSvc->resources().assetPath("Organisms/") + currentFileName();
		loadCluster(path);
		m_currentFilePath = path;
	}

	void ClusterEditor::loadCluster(const std::string& path, bool addToRecent, bool preserveSuppress)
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

} // namespace WeirdEngine::Tools
