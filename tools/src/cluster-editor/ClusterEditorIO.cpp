#include "cluster-editor/ClusterEditor.h"
#include "weird-engine/CompactJson.h"
#include "weird-engine/shapes/NodeGraph.h"
#include "weird-engine/shapes/NodeGraphPresets.h"
#include "weird-engine/shapes/NodeGraphSerializer.h"
#include <fstream>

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

		auto rbArray = m_tempRegistry->getComponentArray<RigidBody2D>();
		if (rbArray)
		{
			for (size_t i = 0; i < rbArray->getSize(); ++i)
			{
				Entity e = rbArray->getEntityAtIdx(i);
				if (isEditorInternal(e) || !hasTransform(e))
				{
					continue;
				}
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

	Entity ClusterEditor::assignStableEntityId(Entity e)
	{
		if (!isValidEntityId(e))
		{
			return INVALID_ENTITY;
		}
		auto it = m_stableEntityIds.find(e);
		if (it != m_stableEntityIds.end() && it->second != INVALID_ENTITY)
		{
			return it->second;
		}
		const Entity stable{m_nextStableEntityId++};
		m_stableEntityIds[e] = stable;
		return stable;
	}

	void ClusterEditor::releaseStableEntityId(Entity e)
	{
		m_stableEntityIds.erase(e);
	}

	void ClusterEditor::ensureAllStableEntityIds()
	{
		for (const BallInfo& ball : m_balls)
		{
			assignStableEntityId(ball.entity);
		}
		for (Entity shapeEnt : m_shapes)
		{
			assignStableEntityId(shapeEnt);
		}
		for (const DistanceLink& link : m_links)
		{
			assignStableEntityId(link.constraintEntity);
		}
	}

	void ClusterEditor::syncStableEntityIdsFromLoaded(const std::unordered_map<Entity, Entity>& loadedSourceIds,
													  bool resetCounter)
	{
		m_stableEntityIds.clear();
		if (resetCounter)
		{
			m_nextStableEntityId = 1;
		}
		for (const auto& [runtimeEnt, sourceId] : loadedSourceIds)
		{
			if (!isValidEntityId(runtimeEnt) || sourceId == INVALID_ENTITY)
			{
				continue;
			}
			m_stableEntityIds[runtimeEnt] = sourceId;
			if (sourceId.id >= m_nextStableEntityId)
			{
				m_nextStableEntityId = sourceId.id + 1;
			}
		}
		ensureAllStableEntityIds();
	}

	void ClusterEditor::destroyClusterEntities()
	{
		m_stableEntityIds.clear();
		for (DistanceLink& link : m_links)
		{
			if (m_tempSvc)
			{
				m_tempSvc->names().removeName(link.constraintEntity);
				m_tempSvc->tags().removeAllTags(link.constraintEntity);
			}
			m_tempRegistry->destroyEntity(link.constraintEntity);
		}
		m_links.clear();
		m_linkNameEntity = INVALID_ENTITY;
		m_nameErrorEntity = INVALID_ENTITY;
		m_nameErrorMsg.clear();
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
		m_nextStableEntityId = 1;

		m_leftAction = LeftAction::None;
		m_ballDrag.balls.clear();
		m_shapeDrag.shape = INVALID_ENTITY;
		m_shapeDrag.boundHint = false;
		m_boxSelect.baseBalls.clear();
		m_linkModify.draggedConstraint = static_cast<Entity>(-1);
		m_constraintStartBall = static_cast<Entity>(-1);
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
		resetRotateDragState();
		m_rightPan.wasDown = false;
		m_rightPan.didDrag = false;
		clearAllSelection();
		m_currentFilePath.clear();
		std::snprintf(m_fileNameBuf, sizeof(m_fileNameBuf), "cluster");
		m_relax.active = false;
		m_relax.stable = false;
		m_relax.velocities.clear();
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

		ensureAllStableEntityIds();
		SceneSerializer::save(*this, finalPath, &m_stableEntityIds);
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
		std::string defaultLoc = getDefaultDialogDirectory();
		m_fileDialogs.openFile(FileDialogTag::OpenCluster, {{"Weird Cluster (*.weirdcluster)", "weirdcluster"}},
							   defaultLoc);
#endif
	}

	void ClusterEditor::openSaveFileDialog()
	{
#ifdef __EMSCRIPTEN__
		saveClusterFromName();
#else
		std::string defaultLoc = currentFileName();
		std::string defaultDir = getDefaultDialogDirectory();
		if (!defaultDir.empty())
		{
			defaultLoc = (std::filesystem::path(defaultDir) / defaultLoc).string();
		}
		m_fileDialogs.saveFile(FileDialogTag::SaveCluster, {{"Weird Cluster (*.weirdcluster)", "weirdcluster"}},
							   defaultLoc);
#endif
	}

	void ClusterEditor::openCustomShapeDialog()
	{
#ifndef __EMSCRIPTEN__
		std::string defaultLoc = getDefaultDialogDirectory();
		m_fileDialogs.openFile(FileDialogTag::OpenCustomShape, {{"Weird Shape (*.weirdshape)", "weirdshape"}},
							   defaultLoc);
#endif
	}

	std::string ClusterEditor::importCustomShapeToAssets(const std::string& sourcePath)
	{
		if (sourcePath.empty())
		{
			return {};
		}

		std::error_code ec;
		std::filesystem::path sourceAbs = std::filesystem::weakly_canonical(sourcePath, ec);
		if (ec)
		{
			ec.clear();
			sourceAbs = std::filesystem::path(sourcePath).lexically_normal();
		}

		std::string projectRoot = ToolsSession::getInstance().getActiveProjectRoot();
		if (projectRoot.empty() && !m_currentFilePath.empty())
		{
			projectRoot = ToolsSession::detectProjectRootFromAssetPath(m_currentFilePath);
		}
		if (projectRoot.empty())
		{
			Logger::warning("[ClusterEditor] No active project root; cannot copy external shape into assets: " +
							sourceAbs.string());
			return sourceAbs.string();
		}

		const std::filesystem::path assetsDir = std::filesystem::path(projectRoot) / "assets";
		std::filesystem::path assetsCanon = std::filesystem::weakly_canonical(assetsDir, ec);
		if (ec)
		{
			ec.clear();
			assetsCanon = assetsDir.lexically_normal();
		}

		const std::filesystem::path rel = sourceAbs.lexically_relative(assetsCanon);
		if (!rel.empty() && rel.native() != std::filesystem::path(".").native() && *rel.begin() != "..")
		{
			return sourceAbs.string();
		}

		if (!std::filesystem::exists(assetsCanon, ec))
		{
			ec.clear();
			if (!std::filesystem::create_directories(assetsCanon, ec) && ec)
			{
				Logger::error("[ClusterEditor] Failed to create project assets folder '" + assetsCanon.string() +
							  "': " + ec.message());
				return {};
			}
		}

		auto filesHaveSameContent = [](const std::filesystem::path& a, const std::filesystem::path& b) -> bool
		{
			std::error_code sizeEc;
			const auto sizeA = std::filesystem::file_size(a, sizeEc);
			if (sizeEc)
			{
				return false;
			}
			const auto sizeB = std::filesystem::file_size(b, sizeEc);
			if (sizeEc || sizeA != sizeB)
			{
				return false;
			}
			std::ifstream inA(a, std::ios::binary);
			std::ifstream inB(b, std::ios::binary);
			if (!inA.is_open() || !inB.is_open())
			{
				return false;
			}
			return std::equal(std::istreambuf_iterator<char>(inA), std::istreambuf_iterator<char>(),
							  std::istreambuf_iterator<char>(inB));
		};

		const std::string stem = sourceAbs.stem().string();
		const std::string ext = sourceAbs.extension().string();
		std::filesystem::path destPath = assetsCanon / sourceAbs.filename();
		int counter = 1;
		while (std::filesystem::exists(destPath, ec))
		{
			ec.clear();
			if (filesHaveSameContent(sourceAbs, destPath))
			{
				syncResourceBasePath();
				refreshCustomShapeEntries();
				return destPath.string();
			}
			destPath = assetsCanon / (stem + "_" + std::to_string(counter++) + ext);
		}
		ec.clear();

		std::filesystem::copy_file(sourceAbs, destPath, std::filesystem::copy_options::none, ec);
		if (ec)
		{
			Logger::error("[ClusterEditor] Failed to copy shape '" + sourceAbs.string() + "' to '" + destPath.string() +
						  "': " + ec.message());
			return {};
		}

		syncResourceBasePath();
		refreshCustomShapeEntries();
		Logger::log("[ClusterEditor] Imported custom shape into project assets: " + destPath.string());
		return destPath.string();
	}

	std::string ClusterEditor::createNewShapeAsset(std::string name)
	{
		if (name.empty())
		{
			name = "NewShape";
		}
		if (name.ends_with(".weirdshape"))
		{
			name = name.substr(0, name.size() - 11);
		}
		if (name.empty())
		{
			name = "NewShape";
		}

		std::string projectRoot = ToolsSession::getInstance().getActiveProjectRoot();
		if (projectRoot.empty() && !m_currentFilePath.empty())
		{
			projectRoot = ToolsSession::detectProjectRootFromAssetPath(m_currentFilePath);
		}
		if (projectRoot.empty())
		{
			return {};
		}

		const std::filesystem::path targetDir = std::filesystem::path(projectRoot) / "assets";
		std::error_code ec;
		std::filesystem::create_directories(targetDir, ec);
		if (ec)
		{
			Logger::error("[ClusterEditor] Failed to create project assets folder '" + targetDir.string() +
						  "': " + ec.message());
			return {};
		}

		std::string finalName = name + ".weirdshape";
		std::filesystem::path finalPath = targetDir / finalName;
		int counter = 1;
		while (std::filesystem::exists(finalPath, ec))
		{
			ec.clear();
			finalName = name + "_" + std::to_string(counter++) + ".weirdshape";
			finalPath = targetDir / finalName;
		}

		NodeGraph graph;
		NodeGraphPresets::loadCircle(graph);
		const nlohmann::json j = NodeGraphSerializer::serialize(graph);

		std::ofstream outFile(finalPath);
		if (!outFile.is_open())
		{
			Logger::error("[ClusterEditor] Failed to create shape asset at: " + finalPath.string());
			return {};
		}
		outFile << WeirdEngine::dumpCompactJson(j, 2);
		outFile.close();

		syncResourceBasePath();
		refreshCustomShapeEntries();
		Logger::log("[ClusterEditor] Created new shape asset: " + finalPath.string());
		return finalPath.string();
	}

	void ClusterEditor::requestNewCustomShape(bool forAddTool)
	{
		if (m_tempSvc == nullptr)
		{
			return;
		}
		std::string projectRoot = ToolsSession::getInstance().getActiveProjectRoot();
		if (projectRoot.empty() && !m_currentFilePath.empty())
		{
			projectRoot = ToolsSession::detectProjectRootFromAssetPath(m_currentFilePath);
		}
		if (projectRoot.empty())
		{
			ToolsSession::getInstance().openNewShapeInEditor(*m_tempSvc, SCENE_CLUSTER_EDITOR);
			return;
		}
		m_newShapeForAddTool = forAddTool;
		std::snprintf(m_newShapeNameBuf, sizeof(m_newShapeNameBuf), "%s", "NewShape");
		m_openNewShapeModal = true;
	}

	void ClusterEditor::pollFileActions()
	{
		for (auto& res : m_fileDialogs.drain())
		{
			if (res.error && !res.errorMessage.empty())
			{
				Logger::error("[ClusterEditor] File dialog failed: " + res.errorMessage);
			}

			switch (res.tag)
			{
				case FileDialogTag::OpenCluster:
					if (!res.cancelled && !res.path.empty())
					{
						loadCluster(res.path, true);
						m_currentFilePath = res.path;
					}
					break;
				case FileDialogTag::OpenCustomShape:
					if (m_pickCustomShapeForAddTool)
					{
						m_pickCustomShapeForAddTool = false;
						m_hasPendingCustomShapePos = false;
						if (!res.cancelled && !res.path.empty())
						{
							const std::string importedPath = importCustomShapeToAssets(res.path);
							if (!importedPath.empty())
							{
								m_addShapeIsCustom = true;
								m_selectedAddCustomShapePath = importedPath;
							}
						}
					}
					else
					{
						const bool hadPendingPos = m_hasPendingCustomShapePos;
						m_hasPendingCustomShapePos = false;
						if (!res.cancelled && !res.path.empty())
						{
							const std::string importedPath = importCustomShapeToAssets(res.path);
							if (!importedPath.empty())
							{
								const Entity created =
									addCustomShape(importedPath, hadPendingPos ? &m_pendingCustomShapePos : nullptr);
								if (isValidEntityId(created) && m_activeSideTab != SideTab::Inspector &&
									m_activeSideTab != SideTab::Shapes)
								{
									requestSideTab(SideTab::Inspector);
								}
							}
						}
					}
					break;
				case FileDialogTag::SaveCluster:
					if (!res.cancelled && !res.path.empty())
					{
						saveClusterTo(res.path);
						m_unsavedPrompt.notifySaveFinished(!isClusterDirty());
					}
					else
					{
						m_unsavedPrompt.notifySaveFinished(false);
					}
					break;
			}
		}
	}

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
		saveClusterTo(m_tempSvc->resources().assetPath("organisms/") + currentFileName());
	}

	void ClusterEditor::loadClusterFromName()
	{
		// Only used by the Emscripten file fallback; keep it referenced everywhere
		// to avoid dead-code surprises when building for the web.
		const std::string path = m_tempSvc->resources().assetPath("organisms/") + currentFileName();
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
		std::unordered_map<Entity, Entity> loadedSourceIds;
		SceneSerializer::load(*this, path, &loadedNames, false, &loadedEntities, &loadedSourceIds);

		for (const auto& [name, entity] : loadedNames)
		{
			m_tempSvc->names().setName(entity, name);
		}

		rebuildTrackedEntitiesFromRegistry();
		syncStableEntityIdsFromLoaded(loadedSourceIds, true);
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
