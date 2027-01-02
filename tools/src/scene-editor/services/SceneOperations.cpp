#include "scene-editor/services/SceneOperations.h"
#include "shared/ShapeEditorUtils.h"

#include "ToolsSession.h"
#include "weird-engine.h"
#include "weird-engine/CompactJson.h"
#include "weird-engine/components/FlyMovement.h"
#include "weird-engine/components/FlyMovement2D.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-engine/systems/PhysicsSystem2D.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-physics/components/DistanceConstraint.h"
#include "weird-physics/components/RigidBody.h"
#include "weird-physics/components/Spring.h"
#include "weird-renderer/components/Button.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/components/SDFRenderer.h"
#include "weird-renderer/components/Shape.h"
#include "weird-renderer/components/TextRenderer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <imgui.h>
#include <json/json.h>
#include <limits>
#include <unordered_set>

namespace WeirdEngine::Tools::SceneEd
{
	SceneOperations::SceneOperations(EditorContext& context)
		: m_ctx(context)
	{
	}

	SceneOperations::~SceneOperations() = default;

	void SceneOperations::newScene()
	{
		resetSceneContents();
		resetUndoBaseline(false);
		Logger::log("[SceneEditor] Cleared scene.");
	}

	void SceneOperations::resetSceneContents()
	{
		Entity camEntity = m_ctx.services->render().getCameraEntity();

		// 1. Destroy all non-camera entities
		for (Entity e = 0; e < m_ctx.registry->getEntityCount(); ++e)
		{
			if (e != camEntity && !m_ctx.registry->isEntityDestroyed(e))
			{
				m_ctx.registry->destroyEntity(e);
			}
		}

		// 2. Clear all names and tags
		m_ctx.services->names().clear();
		m_ctx.services->tags().clear();

		// 3. Free removed component arrays and entities immediately
		m_ctx.registry->freeRemovedComponents();

		// 4. Reset physics bodies, particles, and shapes (keep resumed so renderer simulation time stays active)
		m_ctx.simulation2D->resetBodiesAndShapes();
		m_ctx.simulation2D->resume();
		m_ctx.simulation2D->setGravity(0.0f);
		m_ctx.simulation2D->setDamping(1.0f);
		m_ctx.isSimulating = false;
		m_ctx.hasSnapshot = false;

		// 5. Clear clusters
		m_ctx.services->clusters().clear();
		m_ctx.clusterRestData.clear();
		m_ctx.clusterAssetWriteTimes.clear();

		// 6. Reset materials
		for (size_t i = 0; i < 16; ++i)
		{
			auto& mat = m_ctx.services->materials2D().get(static_cast<uint16_t>(i));
			mat.id = static_cast<uint16_t>(i);
			mat.name = (i == 0) ? "default" : ("mat_" + std::to_string(i));
			mat.color = (i < ColorPalette::Default.size()) ? vec4(ColorPalette::Default[i], 1.0f) : vec4(1.0f);
			mat.secondaryColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
			mat.pattern = Pattern2D::None;
			mat.patternScale = 1.0f;
			mat.emission = 0.0f;
			mat.subsurface = 1.0f;
			mat.roughness = 0.12f;
			mat.customPatternCode.clear();
		}

		// 6b. Reset background & 2D lighting
		auto& bg = m_ctx.services->render().getBackground();
		bg = BackgroundParams{};
		bg.parallax = 1.0f;
		m_ctx.services->render().getLighting2D() = Lighting2DSettings{};

		// 7. Update render contexts
		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.uiRenderContext->shapesNeedUpdate = true;

		// 8. Reset editor selection and state
		m_ctx.deselectAll();
		m_ctx.groups.clear();
		m_ctx.nextGroupId = 1;
		m_ctx.clusterRestData.clear();
		m_ctx.missingAssets.clear();
		m_ctx.missingShapeAssetRefs.clear();
		m_ctx.currentScenePath.clear();
		m_ctx.isSceneDirty = false;
		m_ctx.hasShiftAnchor = false;
		m_ctx.hasPendingShift = false;
		m_ctx.renamingGroupId = 0;
		m_ctx.layerEditEntity = INVALID_ENTITY;
		m_ctx.layerEditValue = 0;
		m_ctx.multiSelectShapeLayer = 0;
	}

	void SceneOperations::openLoadSceneDialog()
	{
		std::string defaultPath = m_ctx.project.isOpen() ? m_ctx.project.getAssetsPath().string() : "";
		m_fileDialogs.openFile(FileDialogTag::OpenScene, {{"Weird Scene (*.weirdscene)", "weirdscene"}}, defaultPath);
	}

	void SceneOperations::openSaveSceneDialog()
	{
		std::string defaultPath = m_ctx.currentScenePath;
		if (defaultPath.empty())
		{
			defaultPath = m_ctx.project.isOpen() ? (m_ctx.project.getAssetsPath() / "scene.weirdscene").string()
												 : "scene.weirdscene";
		}
		m_fileDialogs.saveFile(FileDialogTag::SaveScene, {{"Weird Scene (*.weirdscene)", "weirdscene"}}, defaultPath);
	}

	void SceneOperations::saveScenePrompt()
	{
		if (!m_ctx.currentScenePath.empty())
		{
			saveScene(m_ctx.currentScenePath);
		}
		else
		{
			openSaveSceneDialog();
		}
	}

	void SceneOperations::loadScene(const std::string& path)
	{
		resetSceneContents();
		std::unordered_map<Entity, Entity> newToSaved;
		if (m_ctx.scene)
		{
			SceneSerializer::load(reinterpret_cast<Scene&>(*m_ctx.scene), path, nullptr, true, nullptr, &newToSaved);
		}
		std::unordered_map<Entity, Entity> savedToNew;
		savedToNew.reserve(newToSaved.size());
		for (const auto& [newEnt, savedEnt] : newToSaved)
		{
			savedToNew[savedEnt] = newEnt;
		}
		ShapeBindingSystem::update(*m_ctx.registry);
		syncAllConstraintsClusterMembership();
		m_ctx.currentScenePath = path;
		m_ctx.isSceneDirty = false;

		// Restore editor groups from scene file (entity IDs are already remapped by SceneSerializer::load)
		try
		{
			std::ifstream inFile(path);
			if (inFile.is_open())
			{
				nlohmann::json j;
				inFile >> j;
				inFile.close();

				if (j.contains("entities") && j["entities"].is_array())
				{
					for (const auto& ej : j["entities"])
					{
						if (!ej.is_object() || !ej.contains("id") || !ej["id"].is_number_unsigned())
						{
							continue;
						}
						Entity savedEnt = static_cast<Entity>(ej["id"].get<uint32_t>());
						auto it = savedToNew.find(savedEnt);
						if (it == savedToNew.end() || !m_ctx.registry->isEntityAlive(it->second))
						{
							continue;
						}
						Entity liveEnt = it->second;

						if (ej.contains("shape") && ej["shape"].is_object() && ej["shape"].contains("assetPath") &&
							ej["shape"]["assetPath"].is_string() && m_ctx.registry->hasComponent<Shape>(liveEnt))
						{
							const std::string shapeAssetPath = ej["shape"]["assetPath"].get<std::string>();
							if (!shapeAssetPath.empty())
							{
								const auto& s = m_ctx.registry->getComponent<Shape>(liveEnt);
								if (m_ctx.services->shapes().getCustomShapeData(s.distanceFieldId) == nullptr)
								{
									m_ctx.missingShapeAssetRefs.push_back({liveEnt, false, shapeAssetPath});
								}
							}
						}

						if (ej.contains("uiShape") && ej["uiShape"].is_object() &&
							ej["uiShape"].contains("assetPath") && ej["uiShape"]["assetPath"].is_string() &&
							m_ctx.registry->hasComponent<UIShape>(liveEnt))
						{
							const std::string uiShapeAssetPath = ej["uiShape"]["assetPath"].get<std::string>();
							if (!uiShapeAssetPath.empty())
							{
								const auto& s = m_ctx.registry->getComponent<UIShape>(liveEnt);
								if (m_ctx.services->shapes().getCustomShapeData(s.distanceFieldId) == nullptr)
								{
									m_ctx.missingShapeAssetRefs.push_back({liveEnt, true, uiShapeAssetPath});
								}
							}
						}
					}
				}

				if (j.contains("editorGroups") && j["editorGroups"].is_array())
				{
					for (const auto& gj : j["editorGroups"])
					{
						EditorGroup g;
						g.id = gj.value("id", m_ctx.nextGroupId);
						g.name = gj.value("name", "Group " + std::to_string(g.id));
						if (gj.contains("entities") && gj["entities"].is_array())
						{
							for (const auto& ej : gj["entities"])
							{
								if (!ej.is_number_unsigned())
								{
									continue;
								}
								Entity savedEnt = static_cast<Entity>(ej.get<uint32_t>());
								auto it = savedToNew.find(savedEnt);
								if (it == savedToNew.end() || !m_ctx.registry->isEntityAlive(it->second))
								{
									continue;
								}
								Entity mappedEnt = it->second;
								if (std::find(g.entities.begin(), g.entities.end(), mappedEnt) == g.entities.end())
								{
									g.entities.push_back(mappedEnt);
								}
							}
						}
						if (gj.contains("clusterIds") && gj["clusterIds"].is_array())
						{
							for (const auto& cj : gj["clusterIds"])
							{
								if (!cj.is_number_unsigned())
								{
									continue;
								}
								uint32_t cId = cj.get<uint32_t>();
								if (m_ctx.services->clusters().getById(cId) != nullptr &&
									std::find(g.clusterIds.begin(), g.clusterIds.end(), cId) == g.clusterIds.end())
								{
									g.clusterIds.push_back(cId);
								}
							}
						}
						m_ctx.nextGroupId = std::max(m_ctx.nextGroupId, g.id + 1);
						m_ctx.groups.push_back(std::move(g));
					}
				}
			}
		}
		catch (const std::exception& ex)
		{
			Logger::log("[SceneEditor] Error loading editor groups: " + std::string(ex.what()));
		}
		cleanGroups();

		// Record current cluster asset timestamps so live hot-reloading works without triggering a duplicate reload
		for (const auto& c : m_ctx.services->clusters().getAll())
		{
			if (c.assetPath.empty())
			{
				continue;
			}
			std::filesystem::path resolved = resolveClusterPath(c.assetPath);
			std::error_code ec;
			if (std::filesystem::is_regular_file(resolved, ec) && !ec)
			{
				auto assetWriteTime = std::filesystem::last_write_time(resolved, ec);
				if (!ec)
				{
					std::string normPath = ShapeService::normalizePath(resolved.string());
					m_ctx.clusterAssetWriteTimes[normPath] = assetWriteTime;
				}
			}
		}

		refreshMissingAssets(true);
		if (!m_ctx.missingAssets.empty())
		{
			Logger::log("[SceneEditor] Detected " + std::to_string(m_ctx.missingAssets.size()) +
						" missing asset reference(s). Use Tools -> Fix Missing Assets... to repair.");
		}

		resetUndoBaseline(m_ctx.isSceneDirty);
		Logger::log("[SceneEditor] Loaded scene: " + path);
		ToolsSession::getInstance().addRecentScene(path);
		if (m_ctx.project.isOpen())
		{
			ToolsSession::getInstance().setLastSceneForProject(m_ctx.project.getRoot().string(), path);
		}
	}

	bool SceneOperations::loadLastSceneForProject()
	{
		if (!m_ctx.project.isOpen())
		{
			return false;
		}
		const std::string lastScene =
			ToolsSession::getInstance().getLastSceneForProject(m_ctx.project.getRoot().string());
		std::error_code ec;
		if (!lastScene.empty() && std::filesystem::is_regular_file(lastScene, ec) && !ec)
		{
			loadScene(lastScene);
			return true;
		}
		return false;
	}

	void SceneOperations::saveScene(const std::string& path)
	{
		if (m_ctx.isSimulating)
		{
			toggleSimulation();
		}

		if (m_ctx.services && m_ctx.scene && hasPendingEditorEdit())
		{
			syncUndoStateIfChanged();
		}

		std::string finalPath = path;
		if (!finalPath.ends_with(".weirdscene"))
		{
			finalPath += ".weirdscene";
		}

		m_ctx.services->serialization().saveScene(finalPath);
		m_ctx.currentScenePath = finalPath;
		m_ctx.isSceneDirty = false;
		if (m_ctx.project.isOpen())
		{
			ToolsSession::getInstance().setLastSceneForProject(m_ctx.project.getRoot().string(), finalPath);
		}
		m_ctx.project.scanAssets();

		// Persist editor groups in scene file
		try
		{
			std::ifstream inFile(finalPath);
			if (inFile.is_open())
			{
				nlohmann::json j;
				inFile >> j;
				inFile.close();

				cleanGroups();
				nlohmann::json groupsJson = nlohmann::json::array();
				for (const auto& g : m_ctx.groups)
				{
					nlohmann::json gj;
					gj["id"] = g.id;
					gj["name"] = g.name;
					gj["entities"] = nlohmann::json::array();
					for (Entity e : g.entities)
					{
						gj["entities"].push_back(static_cast<uint32_t>(e));
					}
					gj["clusterIds"] = g.clusterIds;
					groupsJson.push_back(gj);
				}
				j["editorGroups"] = groupsJson;

				std::ofstream outFile(finalPath);
				if (outFile.is_open())
				{
					outFile << WeirdEngine::dumpCompactJson(j, 2);
					outFile.close();
				}
			}
		}
		catch (const std::exception& ex)
		{
			Logger::log("[SceneEditor] Error saving editor groups: " + std::string(ex.what()));
		}

		if (m_ctx.services && m_ctx.scene)
		{
			flushDesignPhysicsSync();
			m_committedState = captureUndoState();
			m_hasCommittedState = true;
			m_undoHistory.markClean();
		}
		else
		{
			m_undoHistory.markClean();
		}
		m_ctx.isSceneDirty = false;
		m_pendingUndoSync = false;
		m_lastSyncedEditCount = m_ctx.isSceneDirty.editCount;

		Logger::log("[SceneEditor] Saved scene to " + finalPath);
		ToolsSession::getInstance().addRecentScene(finalPath);
	}

	void SceneOperations::confirmIfDirty(std::function<void()> action)
	{
		if (m_ctx.services && m_ctx.scene && !m_ctx.isSimulating && !m_ctx.isDragging && hasPendingEditorEdit())
		{
			syncUndoStateIfChanged();
		}
		std::string docName = !m_ctx.currentScenePath.empty()
								  ? std::filesystem::path(m_ctx.currentScenePath).filename().string()
								  : "Untitled Scene";
		m_ctx.unsavedPrompt.request(m_ctx.isSceneDirty, std::move(docName), std::move(action));
	}

	void SceneOperations::saveBeforeProceed(std::function<void()> action)
	{
		if (m_ctx.services && m_ctx.scene && !m_ctx.isSimulating && !m_ctx.isDragging && hasPendingEditorEdit())
		{
			syncUndoStateIfChanged();
		}
		m_ctx.unsavedPrompt.saveAndThen(
			m_ctx.isSceneDirty,
			[this]() -> bool
			{
				if (m_ctx.isSimulating)
				{
					toggleSimulation();
				}
				if (!m_ctx.currentScenePath.empty())
				{
					saveScene(m_ctx.currentScenePath);
					return !m_ctx.isSceneDirty;
				}
				openSaveSceneDialog();
				return false;
			},
			std::move(action));
	}

	void SceneOperations::requestNewScene()
	{
		confirmIfDirty([this]() { newScene(); });
	}

	void SceneOperations::requestOpenLoadSceneDialog()
	{
		confirmIfDirty([this]() { openLoadSceneDialog(); });
	}

	void SceneOperations::requestLoadScene(const std::string& path)
	{
		confirmIfDirty([this, path]() { loadScene(path); });
	}

	void SceneOperations::renderUnsavedChangesModal()
	{
		m_ctx.unsavedPrompt.render(
			[this]() -> bool
			{
				if (m_ctx.isSimulating)
				{
					toggleSimulation();
				}
				if (!m_ctx.currentScenePath.empty())
				{
					saveScene(m_ctx.currentScenePath);
					return !m_ctx.isSceneDirty;
				}
				openSaveSceneDialog();
				return false;
			},
			[this]()
			{
				if (m_ctx.isSimulating)
				{
					toggleSimulation();
				}
				m_ctx.isSceneDirty = false;
				m_undoHistory.markClean();
			});
	}

	void SceneOperations::pollFileActions()
	{
		for (auto& res : m_fileDialogs.drain())
		{
			if (res.error && !res.errorMessage.empty())
			{
				Logger::error("[SceneEditor] File dialog failed: " + res.errorMessage);
			}

			switch (res.tag)
			{
				case FileDialogTag::OpenScene:
					if (!res.cancelled && !res.path.empty())
					{
						loadScene(res.path);
					}
					break;
				case FileDialogTag::SaveScene:
					if (!res.cancelled && !res.path.empty())
					{
						saveScene(res.path);
						m_ctx.unsavedPrompt.notifySaveFinished(!m_ctx.isSceneDirty);
					}
					else
					{
						m_ctx.unsavedPrompt.notifySaveFinished(false);
					}
					break;
				case FileDialogTag::BrowseMissingCluster:
				case FileDialogTag::BrowseMissingShape:
					if (!res.cancelled && !res.path.empty())
					{
						const MissingAssetKind kind = (res.tag == FileDialogTag::BrowseMissingCluster)
														  ? MissingAssetKind::Cluster
														  : MissingAssetKind::CustomShape;
						m_ctx.project.scanAssets();
						for (auto& entry : m_ctx.missingAssets)
						{
							if (entry.kind == kind && entry.assetPath == res.context)
							{
								entry.selectedReplacementPath = res.path;
								entry.isAutoSuggested = false;
								break;
							}
						}
					}
					break;
			}
		}
	}

	Entity SceneOperations::spawnDefaultShape(uint16_t shapeType, vec2 pos)
	{
		Entity e = m_ctx.registry->createEntity();
		const int32_t nextOrder = ShapeService::computeNextOrder<Shape>(*m_ctx.registry, 0);

		auto& s = m_ctx.registry->addComponent<Shape>(e);
		s.distanceFieldId = shapeType;
		s.combination = CombinationType::Addition;
		s.hasCollisions = true;
		s.layer = 0;
		s.order = nextOrder;
		s.material = 1;
		s.smoothFactor = 1.0f;

		Shared::initDefaultShapeParameters(s, shapeType, pos);

		m_ctx.registry->setComponentDirty(s);
		m_ctx.worldRenderContext->shapesNeedUpdate = true;

		selectEntity(e, false);
		m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(e)};
		m_ctx.hasShiftAnchor = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		return e;
	}

	Entity SceneOperations::spawnCustomShape(const std::string& assetPath, vec2 pos)
	{
		ShapeId id = m_ctx.services->shapes().loadCustomShape(assetPath);
		Entity e = m_ctx.registry->createEntity();
		const int32_t nextOrder = ShapeService::computeNextOrder<Shape>(*m_ctx.registry, 0);

		auto& s = m_ctx.registry->addComponent<Shape>(e);
		s.distanceFieldId = id;
		s.combination = CombinationType::Addition;
		s.hasCollisions = true;
		s.layer = 0;
		s.order = nextOrder;
		s.material = 2;
		s.smoothFactor = 1.0f;
		if (const auto* customData = m_ctx.services->shapes().getCustomShapeData(id))
		{
			std::copy(customData->defaultParameters.begin(), customData->defaultParameters.end(), s.parameters);
		}

		if (pos.x != 0.0f || pos.y != 0.0f)
		{
			offsetShapeParameters(s, pos);
		}

		m_ctx.registry->setComponentDirty(s);
		m_ctx.worldRenderContext->shapesNeedUpdate = true;

		std::filesystem::path p(assetPath);
		std::string baseName = p.stem().string();
		if (!baseName.empty())
		{
			std::string name = baseName + "_" + std::to_string(static_cast<uint32_t>(e));
			m_ctx.services->names().setName(e, name);
		}

		selectEntity(e, false);
		m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(e)};
		m_ctx.hasShiftAnchor = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		return e;
	}

	Entity SceneOperations::spawnEmptyEntity(vec2 pos)
	{
		Entity e = m_ctx.registry->createEntity();
		auto& t = m_ctx.registry->addComponent<Transform>(e);
		t.position = vec3(pos.x, pos.y, 0.0f);
		m_ctx.registry->setComponentDirty(t);

		m_ctx.services->names().setName(e, makeUniqueEntityName("Empty"));

		selectEntity(e, false);
		m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(e)};
		m_ctx.hasShiftAnchor = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		return e;
	}

	Entity SceneOperations::spawnLight2D(Light2DType type, vec2 pos)
	{
		Entity e = m_ctx.registry->createEntity();
		auto& t = m_ctx.registry->addComponent<Transform>(e);
		t.position = vec3(pos.x, pos.y, 0.0f);
		m_ctx.registry->setComponentDirty(t);

		auto& light = m_ctx.registry->addComponent<Light2DComponent>(e);
		light.type = type;
		light.castShadows = true;
		std::string baseName = "Light";
		switch (type)
		{
			case Light2DType::Directional:
				baseName = "DirectionalLight";
				light.color = vec4(1.0f, 0.98f, 0.92f, 1.0f);
				light.direction = vec2(0.70710678f, 0.70710678f);
				break;
			case Light2DType::Point:
				baseName = "PointLight";
				light.color = vec4(1.0f, 0.90f, 0.72f, 1.0f);
				light.radius = 12.0f;
				break;
			case Light2DType::Cone:
				baseName = "ConeLight";
				light.color = vec4(1.0f, 0.95f, 0.80f, 1.2f);
				light.direction = vec2(0.0f, -1.0f);
				light.radius = 18.0f;
				light.coneAngle = 35.0f;
				light.conePenumbra = 10.0f;
				light.coneTilt = 10.0f;
				break;
		}
		m_ctx.registry->setComponentDirty(light);

		m_ctx.services->names().setName(e, makeUniqueEntityName(baseName));

		selectEntity(e, false);
		m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(e)};
		m_ctx.hasShiftAnchor = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		return e;
	}

	void SceneOperations::spawnCluster(const std::string& assetPath, vec2 pos)
	{
		auto& cluster = m_ctx.services->clusters().instantiate(assetPath, pos);
		bool nameCollision = false;
		for (const auto& c : m_ctx.services->clusters().getAll())
		{
			if (c.id != cluster.id && c.name == cluster.name)
			{
				nameCollision = true;
				break;
			}
		}
		if (nameCollision)
		{
			cluster.name = makeUniqueClusterName(cluster.name);
		}
		ShapeBindingSystem::update(*m_ctx.registry);
		syncAllConstraintsClusterMembership();
		selectCluster(cluster.id, false);
		m_ctx.shiftAnchorItem = {HierarchyItemType::Cluster, cluster.id};
		m_ctx.hasShiftAnchor = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;

		std::filesystem::path resolved = resolveClusterPath(assetPath);
		std::error_code ec;
		if (std::filesystem::exists(resolved, ec))
		{
			auto writeTime = std::filesystem::last_write_time(resolved, ec);
			if (!ec)
			{
				m_ctx.clusterAssetWriteTimes[ShapeService::normalizePath(resolved.string())] = writeTime;
			}
		}
	}

	vec2 SceneOperations::getCameraCenterWorld() const
	{
		auto& cam = m_ctx.registry->getComponent<Transform>(m_ctx.services->render().getCameraEntity());
		return vec2(cam.position.x, cam.position.y);
	}

	void SceneOperations::offsetShapeParameters(Shape& s, vec2 delta)
	{
		Shared::offsetShapeParameters(s, m_ctx.services->shapes(), delta);
	}

	vec2 SceneOperations::getShapePosition(const Shape& s, Entity e) const
	{
		if (s.distanceFieldId == DefaultShapes::Line)
		{
			return vec2((s.parameters[DefaultShapes::Line::StartX] + s.parameters[DefaultShapes::Line::EndX]) * 0.5f,
						(s.parameters[DefaultShapes::Line::StartY] + s.parameters[DefaultShapes::Line::EndY]) * 0.5f);
		}

		if (s.distanceFieldId == DefaultShapes::SineWave)
		{
			float x = m_ctx.registry->hasComponent<Transform>(e) ? m_ctx.registry->getComponent<Transform>(e).position.x
																 : 0.0f;
			return vec2(x, s.parameters[DefaultShapes::SineWave::Offset]);
		}

		const auto* customData = m_ctx.services->shapes().getCustomShapeData(s.distanceFieldId);
		if (customData)
		{
			int posXIdx = -1;
			int posYIdx = -1;
			bool hasNamed = false;
			Shared::findCustomShapePositionIndices(*customData, posXIdx, posYIdx, hasNamed);
			if (posXIdx != -1 && posYIdx != -1)
			{
				return vec2(s.parameters[posXIdx], s.parameters[posYIdx]);
			}
			if (hasNamed && m_ctx.registry->hasComponent<Transform>(e))
			{
				return vec2(m_ctx.registry->getComponent<Transform>(e).position);
			}
		}

		if (s.distanceFieldId < DefaultShapes::COUNT_2D)
		{
			return vec2(s.parameters[0], s.parameters[1]);
		}

		if (m_ctx.registry->hasComponent<Transform>(e))
		{
			return vec2(m_ctx.registry->getComponent<Transform>(e).position);
		}

		return vec2(s.parameters[0], s.parameters[1]);
	}

	vec2 SceneOperations::getEntityPosition(Entity e) const
	{
		if (m_ctx.registry->hasComponent<Shape>(e))
		{
			return getShapePosition(m_ctx.registry->getComponent<Shape>(e), e);
		}
		if (m_ctx.registry->hasComponent<Transform>(e))
		{
			return vec2(m_ctx.registry->getComponent<Transform>(e).position);
		}
		return vec2(0.0f);
	}

	void SceneOperations::setEntityPosition(Entity e, vec2 newPos)
	{
		vec2 currentPos = getEntityPosition(e);
		vec2 delta = newPos - currentPos;

		if (m_ctx.registry->hasComponent<Transform>(e))
		{
			auto& t = m_ctx.registry->getComponent<Transform>(e);
			t.position.x = newPos.x;
			t.position.y = newPos.y;
			m_ctx.registry->setComponentDirty(t);
			if (m_ctx.registry->hasComponent<RigidBody2D>(e))
			{
				auto& rb = m_ctx.registry->getComponent<RigidBody2D>(e);
				m_ctx.simulation2D->setPosition(rb.simulationId, newPos);
				m_ctx.simulation2D->setVelocity(rb.simulationId, vec2(0.0f));
				rb.velocity = vec2(0.0f);
				m_ctx.registry->setComponentDirty(rb);
			}
		}
		if (m_ctx.registry->hasComponent<Shape>(e))
		{
			auto& s = m_ctx.registry->getComponent<Shape>(e);
			const bool posBound = m_ctx.registry->hasComponent<ShapeParamBindings>(e) &&
								  Shared::areShapePositionParamsBound(
									  s, m_ctx.registry->getComponent<ShapeParamBindings>(e), m_ctx.services->shapes());
			if (!posBound)
			{
				offsetShapeParameters(s, delta);
				m_ctx.registry->setComponentDirty(s);
			}
		}
		ShapeBindingSystem::update(*m_ctx.registry);
		if (m_ctx.services)
		{
			m_ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::Position);
		}
	}

	vec2 SceneOperations::getLineEndpoint(Entity e, int endpointIndex) const
	{
		if (e == INVALID_ENTITY || m_ctx.registry == nullptr || m_ctx.registry->isEntityDestroyed(e) ||
			!m_ctx.registry->hasComponent<Shape>(e))
		{
			return vec2(0.0f);
		}
		const auto& s = m_ctx.registry->getComponent<Shape>(e);
		if (s.distanceFieldId != DefaultShapes::Line)
		{
			return getShapePosition(s, e);
		}
		if (endpointIndex == 0)
		{
			return vec2(s.parameters[DefaultShapes::Line::StartX], s.parameters[DefaultShapes::Line::StartY]);
		}
		return vec2(s.parameters[DefaultShapes::Line::EndX], s.parameters[DefaultShapes::Line::EndY]);
	}

	void SceneOperations::setLineEndpoint(Entity e, int endpointIndex, vec2 newPos)
	{
		if (e == INVALID_ENTITY || m_ctx.registry == nullptr || m_ctx.registry->isEntityDestroyed(e) ||
			!m_ctx.registry->hasComponent<Shape>(e))
		{
			return;
		}
		auto& s = m_ctx.registry->getComponent<Shape>(e);
		if (s.distanceFieldId != DefaultShapes::Line)
		{
			setEntityPosition(e, newPos);
			return;
		}
		if (endpointIndex == 0)
		{
			s.parameters[DefaultShapes::Line::StartX] = newPos.x;
			s.parameters[DefaultShapes::Line::StartY] = newPos.y;
		}
		else
		{
			s.parameters[DefaultShapes::Line::EndX] = newPos.x;
			s.parameters[DefaultShapes::Line::EndY] = newPos.y;
		}
		m_ctx.registry->setComponentDirty(s);
		if (m_ctx.worldRenderContext)
		{
			m_ctx.worldRenderContext->shapesNeedUpdate = true;
		}

		const vec2 mid((s.parameters[DefaultShapes::Line::StartX] + s.parameters[DefaultShapes::Line::EndX]) * 0.5f,
					   (s.parameters[DefaultShapes::Line::StartY] + s.parameters[DefaultShapes::Line::EndY]) * 0.5f);
		if (m_ctx.registry->hasComponent<Transform>(e))
		{
			auto& t = m_ctx.registry->getComponent<Transform>(e);
			t.position.x = mid.x;
			t.position.y = mid.y;
			m_ctx.registry->setComponentDirty(t);
			if (m_ctx.registry->hasComponent<RigidBody2D>(e))
			{
				auto& rb = m_ctx.registry->getComponent<RigidBody2D>(e);
				m_ctx.simulation2D->setPosition(rb.simulationId, mid);
				m_ctx.simulation2D->setVelocity(rb.simulationId, vec2(0.0f));
				rb.velocity = vec2(0.0f);
				m_ctx.registry->setComponentDirty(rb);
			}
		}

		if (m_ctx.services)
		{
			m_ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::ShapeParameters |
																 ClusterOverrideFlag::Position);
		}
	}

	void SceneOperations::toggleSimulation()
	{
		m_ctx.clearDragState();
		m_ctx.clearBindingPickState();
		m_ctx.clearBoxSelectState();
		if (!m_ctx.isSimulating)
		{
			if (hasPendingEditorEdit())
			{
				syncUndoStateIfChanged();
			}
			m_ctx.isSimulating = true;
			// Take temporary snapshot before physics simulation
			m_ctx.services->serialization().saveSnapshot("temp_editor.weirdsnap");
			m_ctx.hasSnapshot = true;
			m_ctx.simulation2D->setGravity(m_ctx.playGravity);
			m_ctx.simulation2D->setDamping(m_ctx.playDamping);
			m_ctx.simulation2D->resume();
			Logger::log("[SceneEditor] Simulation started (play mode).");
		}
		else
		{
			m_ctx.isSimulating = false;
			// Revert to snapshot on returning to design mode (keep simulation resumed so renderer time stays alive)
			if (m_ctx.hasSnapshot)
			{
				m_ctx.services->serialization().loadSnapshot("temp_editor.weirdsnap");
				Logger::log("[SceneEditor] Simulation stopped (design mode, reverted to snapshot).");
			}
			m_ctx.simulation2D->setGravity(0.0f);
			m_ctx.simulation2D->setDamping(1.0f);
			m_ctx.simulation2D->resume();
			flushDesignPhysicsSync();
		}
	}

	std::vector<Entity> SceneOperations::getShapesInLayer(uint16_t layer) const
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return {};
		}
		return Shared::getShapesInLayer(*m_ctx.registry, layer, m_ctx.services->render().getCameraEntity(),
										&m_ctx.services->serialization());
	}

	std::vector<uint16_t> SceneOperations::getUsedShapeLayers() const
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return {};
		}
		return Shared::getUsedShapeLayers(*m_ctx.registry, m_ctx.services->render().getCameraEntity(),
										  &m_ctx.services->serialization());
	}

	void SceneOperations::normalizeLayerOrders(uint16_t layer)
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return;
		}
		Shared::normalizeLayerOrders(*m_ctx.registry, layer, m_ctx.services->render().getCameraEntity(),
									 &m_ctx.services->serialization(), [&](Entity ent, uint32_t flags)
									 { m_ctx.services->clusters().markEntityOverride(ent, flags); });
	}

	void SceneOperations::setShapeLayer(Entity e, uint16_t newLayer)
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return;
		}
		if (Shared::setShapeLayer(*m_ctx.registry, e, newLayer, m_ctx.services->render().getCameraEntity(),
								  &m_ctx.services->serialization(), [&](Entity ent, uint32_t flags)
								  { m_ctx.services->clusters().markEntityOverride(ent, flags); }))
		{
			m_ctx.worldRenderContext->shapesNeedUpdate = true;
			m_ctx.isSceneDirty = true;
			m_pendingUndoSync = true;
		}
	}

	void SceneOperations::moveShapeOrderInLayer(Entity e, int delta)
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return;
		}
		if (Shared::moveShapeOrderInLayer(*m_ctx.registry, e, delta, m_ctx.services->render().getCameraEntity(),
										  &m_ctx.services->serialization(), [&](Entity ent, uint32_t flags)
										  { m_ctx.services->clusters().markEntityOverride(ent, flags); }))
		{
			m_ctx.worldRenderContext->shapesNeedUpdate = true;
			m_ctx.isSceneDirty = true;
			m_pendingUndoSync = true;
		}
	}

	void SceneOperations::moveShapeToLayerEdge(Entity e, bool toEnd)
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return;
		}
		if (Shared::moveShapeToLayerEdge(*m_ctx.registry, e, toEnd, m_ctx.services->render().getCameraEntity(),
										 &m_ctx.services->serialization(), [&](Entity ent, uint32_t flags)
										 { m_ctx.services->clusters().markEntityOverride(ent, flags); }))
		{
			m_ctx.worldRenderContext->shapesNeedUpdate = true;
			m_ctx.isSceneDirty = true;
			m_pendingUndoSync = true;
		}
	}

	void SceneOperations::reorderShapeRelativeTo(Entity srcEntity, Entity dstEntity, bool insertAfter)
	{
		if (srcEntity == dstEntity || m_ctx.registry == nullptr || !m_ctx.registry->isEntityAlive(srcEntity) ||
			!m_ctx.registry->isEntityAlive(dstEntity) || !m_ctx.registry->hasComponent<Shape>(srcEntity) ||
			!m_ctx.registry->hasComponent<Shape>(dstEntity))
		{
			return;
		}

		auto& srcShape = m_ctx.registry->getComponent<Shape>(srcEntity);
		const uint16_t oldLayer = srcShape.layer;
		const uint16_t targetLayer = m_ctx.registry->getComponent<Shape>(dstEntity).layer;

		auto targetShapes = getShapesInLayer(targetLayer);
		targetShapes.erase(std::remove(targetShapes.begin(), targetShapes.end(), srcEntity), targetShapes.end());

		auto dstIt = std::find(targetShapes.begin(), targetShapes.end(), dstEntity);
		if (dstIt == targetShapes.end())
		{
			return;
		}

		if (insertAfter)
		{
			++dstIt;
		}
		targetShapes.insert(dstIt, srcEntity);

		if (oldLayer != targetLayer)
		{
			srcShape.layer = targetLayer;
			m_ctx.services->clusters().markEntityOverride(srcEntity, ClusterOverrideFlag::ShapeLayer);
		}

		for (size_t i = 0; i < targetShapes.size(); ++i)
		{
			auto& s = m_ctx.registry->getComponent<Shape>(targetShapes[i]);
			s.order = static_cast<int32_t>(i);
			m_ctx.registry->setComponentDirty(s);
			m_ctx.services->clusters().markEntityOverride(targetShapes[i], ClusterOverrideFlag::ShapeOrder);
		}

		if (oldLayer != targetLayer)
		{
			normalizeLayerOrders(oldLayer);
		}

		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
	}

	uint32_t SceneOperations::getEntityGroupId(Entity e) const
	{
		for (const auto& g : m_ctx.groups)
		{
			if (std::find(g.entities.begin(), g.entities.end(), e) != g.entities.end())
			{
				return g.id;
			}
		}
		return 0;
	}

	std::string SceneOperations::formatEntityLabel(Entity e, const ClusterInstance* parentCluster) const
	{
		if (e == m_ctx.services->render().getCameraEntity())
		{
			return "Main Camera (Entity " + std::to_string(static_cast<uint32_t>(e)) + ")";
		}

		if (parentCluster)
		{
			for (const auto& [name, ent] : parentCluster->localNames)
			{
				if (ent == e)
				{
					return name + " (Entity " + std::to_string(static_cast<uint32_t>(e)) + ")";
				}
			}
		}

		std::string name = m_ctx.services->names().getName(e);
		if (!name.empty())
		{
			return name + " (Entity " + std::to_string(static_cast<uint32_t>(e)) + ")";
		}

		return "Entity " + std::to_string(static_cast<uint32_t>(e));
	}

	bool SceneOperations::hasPendingEditorEdit() const
	{
		return m_pendingUndoSync || (m_ctx.isSceneDirty.editCount != m_lastSyncedEditCount);
	}

	void SceneOperations::flushDesignPhysicsSync()
	{
		if (m_ctx.registry == nullptr || m_ctx.simulation2D == nullptr || m_ctx.isSimulating)
		{
			return;
		}

		// Flush any queued physics commands (e.g. from SceneSerializer::loadFromJson,
		// ClusterService::instantiate, or setEntityPosition), push any dirty ECS edits via
		// PhysicsSystem2D::update, and flush again so Simulation2D read buffers match ECS before
		// captureUndoState(). Simulation2D stays resumed so constraints keep resolving freely.
		m_ctx.simulation2D->flushCommands();
		ECS::PhysicsSystem2D::update(*m_ctx.registry, *m_ctx.simulation2D);
		m_ctx.simulation2D->flushCommands();
	}

	bool SceneOperations::statesEquivalent(const SceneUndoState& a, const SceneUndoState& b)
	{
		if (a.sceneJson != b.sceneJson || a.playGravity != b.playGravity || a.playDamping != b.playDamping ||
			a.groups.size() != b.groups.size())
		{
			return false;
		}

		for (size_t i = 0; i < a.groups.size(); ++i)
		{
			const auto& ga = a.groups[i];
			const auto& gb = b.groups[i];
			if (ga.id != gb.id || ga.name != gb.name || ga.entities != gb.entities || ga.clusterIds != gb.clusterIds)
			{
				return false;
			}
		}

		return true;
	}

	SceneOperations::SceneUndoState SceneOperations::captureUndoState() const
	{
		SceneUndoState state;
		if (m_ctx.scene == nullptr || m_ctx.services == nullptr)
		{
			return state;
		}

		state.sceneJson = SceneSerializer::serializeToJson(static_cast<Scene&>(*m_ctx.scene), m_ctx.currentScenePath);
		state.sceneJson.erase("camera");
		state.groups = m_ctx.groups;
		state.nextGroupId = m_ctx.nextGroupId;
		state.clusterRestData = m_ctx.clusterRestData;
		state.missingShapeAssetRefs = m_ctx.missingShapeAssetRefs;
		state.playGravity = m_ctx.playGravity;
		state.playDamping = m_ctx.playDamping;

		state.selectedEntity = m_ctx.selectedEntity;
		state.selectedClusterId = m_ctx.selectedClusterId;
		state.selectedGroupId = m_ctx.selectedGroupId;
		state.selectedEntities = m_ctx.selectedEntities;
		state.selectedClusterIds = m_ctx.selectedClusterIds;
		return state;
	}

	void SceneOperations::applyUndoState(const SceneUndoState& state)
	{
		if (m_ctx.scene == nullptr || m_ctx.services == nullptr || m_ctx.registry == nullptr)
		{
			return;
		}

		const std::string savedScenePath = m_ctx.currentScenePath;
		const auto savedAssetWriteTimes = m_ctx.clusterAssetWriteTimes;

		resetSceneContents();

		m_ctx.currentScenePath = savedScenePath;
		m_ctx.clusterAssetWriteTimes = savedAssetWriteTimes;

		std::unordered_map<Entity, Entity> newToSaved;
		SceneSerializer::loadFromJson(static_cast<Scene&>(*m_ctx.scene), state.sceneJson, m_ctx.currentScenePath,
									  nullptr, false, nullptr, &newToSaved);

		std::unordered_map<Entity, Entity> savedToNew;
		savedToNew.reserve(newToSaved.size());
		for (const auto& [newEnt, savedEnt] : newToSaved)
		{
			savedToNew[savedEnt] = newEnt;
		}

		const auto remapEntity = [&](Entity savedEnt) -> Entity
		{
			auto it = savedToNew.find(savedEnt);
			if (it != savedToNew.end() && m_ctx.registry->isEntityAlive(it->second))
			{
				return it->second;
			}
			return INVALID_ENTITY;
		};

		m_ctx.clusterRestData = state.clusterRestData;
		m_ctx.playGravity = state.playGravity;
		m_ctx.playDamping = state.playDamping;

		m_ctx.groups.clear();
		m_ctx.nextGroupId = 1;
		for (const auto& sg : state.groups)
		{
			EditorGroup g;
			g.id = sg.id;
			g.name = sg.name;
			for (Entity savedEnt : sg.entities)
			{
				Entity mapped = remapEntity(savedEnt);
				if (mapped != INVALID_ENTITY)
				{
					g.entities.push_back(mapped);
				}
			}
			for (uint32_t cId : sg.clusterIds)
			{
				if (m_ctx.services->clusters().getById(cId) != nullptr)
				{
					g.clusterIds.push_back(cId);
				}
			}
			m_ctx.nextGroupId = (std::max)(m_ctx.nextGroupId, g.id + 1);
			m_ctx.groups.push_back(std::move(g));
		}
		m_ctx.nextGroupId = (std::max)(m_ctx.nextGroupId, state.nextGroupId);

		ShapeBindingSystem::update(*m_ctx.registry);
		syncAllConstraintsClusterMembership();
		cleanGroups();

		m_ctx.missingShapeAssetRefs.clear();
		for (const auto& ref : state.missingShapeAssetRefs)
		{
			Entity mapped = remapEntity(ref.entity);
			if (mapped != INVALID_ENTITY)
			{
				m_ctx.missingShapeAssetRefs.push_back({mapped, ref.isUIShape, ref.assetPath});
			}
		}
		refreshMissingAssets(false);

		if (state.selectedEntity != INVALID_ENTITY)
		{
			m_ctx.selectedEntity = remapEntity(state.selectedEntity);
		}
		for (Entity savedEnt : state.selectedEntities)
		{
			Entity mapped = remapEntity(savedEnt);
			if (mapped != INVALID_ENTITY)
			{
				m_ctx.selectedEntities.insert(mapped);
			}
		}
		if (state.selectedClusterId != 0 && m_ctx.services->clusters().getById(state.selectedClusterId) != nullptr)
		{
			m_ctx.selectedClusterId = state.selectedClusterId;
		}
		for (uint32_t cId : state.selectedClusterIds)
		{
			if (m_ctx.services->clusters().getById(cId) != nullptr)
			{
				m_ctx.selectedClusterIds.insert(cId);
			}
		}
		if (state.selectedGroupId != 0 && findGroup(state.selectedGroupId) != nullptr)
		{
			m_ctx.selectedGroupId = state.selectedGroupId;
		}

		flushDesignPhysicsSync();
		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.uiRenderContext->shapesNeedUpdate = true;
		m_ctx.isSceneDirty = m_undoHistory.isDirty();
		m_committedState = captureUndoState();
		m_hasCommittedState = true;
		m_pendingUndoSync = false;
		m_lastSyncedEditCount = m_ctx.isSceneDirty.editCount;
	}

	bool SceneOperations::canUndo() const
	{
		return !m_ctx.isSimulating && m_undoHistory.canUndo();
	}

	bool SceneOperations::canRedo() const
	{
		return !m_ctx.isSimulating && m_undoHistory.canRedo();
	}

	void SceneOperations::resetUndoBaseline(bool dirty)
	{
		m_undoHistory.clear(dirty);
		m_pendingUndoSync = false;
		m_wasAnyImGuiItemActive = false;
		if (m_ctx.scene != nullptr && m_ctx.services != nullptr)
		{
			flushDesignPhysicsSync();
			m_committedState = captureUndoState();
			m_hasCommittedState = true;
			m_ctx.isSceneDirty = m_undoHistory.isDirty();
		}
		else
		{
			m_hasCommittedState = false;
			m_ctx.isSceneDirty = dirty;
		}
		m_lastSyncedEditCount = m_ctx.isSceneDirty.editCount;
	}

	void SceneOperations::noteViewportDragState(bool isDragging)
	{
		if (isDragging)
		{
			m_pendingUndoSync = true;
		}
	}

	void SceneOperations::syncUndoStateIfChanged()
	{
		if (m_ctx.scene == nullptr || m_ctx.services == nullptr || m_ctx.isSimulating)
		{
			return;
		}

		flushDesignPhysicsSync();
		SceneUndoState current = captureUndoState();
		m_pendingUndoSync = false;
		if (!m_hasCommittedState)
		{
			m_committedState = std::move(current);
			m_hasCommittedState = true;
			m_lastSyncedEditCount = m_ctx.isSceneDirty.editCount;
			return;
		}

		if (!statesEquivalent(current, m_committedState))
		{
			m_undoHistory.push(std::move(m_committedState));
			m_committedState = std::move(current);
			m_ctx.isSceneDirty = m_undoHistory.isDirty();
		}
		m_lastSyncedEditCount = m_ctx.isSceneDirty.editCount;
	}

	void SceneOperations::syncUndoStateAfterUI()
	{
		const bool isItemActive = ImGui::IsAnyItemActive();
		m_wasAnyImGuiItemActive = isItemActive;

		if (m_ctx.isSimulating || m_ctx.isDragging || m_ctx.isBoxSelecting || m_ctx.isArrowNudging || isItemActive ||
			ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			return;
		}

		const bool dirtyFlagMismatch = static_cast<bool>(m_ctx.isSceneDirty) != m_undoHistory.isDirty();
		if (hasPendingEditorEdit() || dirtyFlagMismatch)
		{
			syncUndoStateIfChanged();
			if (static_cast<bool>(m_ctx.isSceneDirty) && !m_undoHistory.isDirty())
			{
				m_undoHistory.markDirty();
			}
			m_lastSyncedEditCount = m_ctx.isSceneDirty.editCount;
		}
	}

	void SceneOperations::undo()
	{
		if (m_ctx.isSimulating || m_ctx.isDragging || m_ctx.isBoxSelecting || m_ctx.isArrowNudging ||
			m_ctx.scene == nullptr || m_ctx.services == nullptr || ImGui::IsAnyItemActive() ||
			ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			return;
		}

		if (hasPendingEditorEdit())
		{
			syncUndoStateIfChanged();
		}

		SceneUndoState target;
		if (m_undoHistory.undo(captureUndoState(), target))
		{
			applyUndoState(target);
		}
	}

	void SceneOperations::redo()
	{
		if (m_ctx.isSimulating || m_ctx.isDragging || m_ctx.isBoxSelecting || m_ctx.isArrowNudging ||
			m_ctx.scene == nullptr || m_ctx.services == nullptr || ImGui::IsAnyItemActive() ||
			ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			return;
		}

		if (hasPendingEditorEdit())
		{
			syncUndoStateIfChanged();
		}

		SceneUndoState target;
		if (m_undoHistory.redo(captureUndoState(), target))
		{
			applyUndoState(target);
		}
	}

} // namespace WeirdEngine::Tools::SceneEd
