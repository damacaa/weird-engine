#include "scene-editor/services/SceneOperations.h"
#include "shared/ShapeEditorUtils.h"

#include "ToolsSession.h"
#include "weird-engine.h"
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
	namespace
	{
		std::string sanitizeClusterFileName(std::string name)
		{
			if (name.ends_with(".weirdcluster"))
			{
				name = name.substr(0, name.size() - 13);
			}
			for (char& c : name)
			{
				if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
					c == '|')
				{
					c = '_';
				}
			}
			while (!name.empty() && (std::isspace(static_cast<unsigned char>(name.front())) || name.front() == '.'))
			{
				name.erase(name.begin());
			}
			while (!name.empty() && (std::isspace(static_cast<unsigned char>(name.back())) || name.back() == '.'))
			{
				name.pop_back();
			}
			if (name.empty())
			{
				name = "NewCluster";
			}
			return name;
		}

		bool isPureConstraintEntity(const Registry& registry, Entity e)
		{
			return (registry.hasComponent<Spring>(e) || registry.hasComponent<DistanceConstraint>(e)) &&
				   !registry.hasComponent<Transform>(e) && !registry.hasComponent<Shape>(e) &&
				   !registry.hasComponent<UIShape>(e) && !registry.hasComponent<Dot>(e) &&
				   !registry.hasComponent<TextRenderer>(e) && !registry.hasComponent<UITextRenderer>(e) &&
				   !registry.hasComponent<Light2DComponent>(e);
		}

		bool hasActiveShapeBindingsJson(const nlohmann::json& ej)
		{
			return ej.contains("shapeParamBindings") && ej["shapeParamBindings"].is_array() &&
				   !ej["shapeParamBindings"].empty();
		}

	} // namespace

	std::filesystem::path SceneOperations::resolveClusterPath(const std::string& assetPath) const
	{
		std::string clean = assetPath;
		std::replace(clean.begin(), clean.end(), '\\', '/');
		std::filesystem::path p(clean);
		if (std::filesystem::exists(p))
			return p;

		std::string filename = p.filename().string();
		std::string relAfterAssets;
		auto assetsPos = clean.find("assets/");
		if (assetsPos != std::string::npos)
		{
			relAfterAssets = clean.substr(assetsPos + 7);
		}

		if (m_ctx.project.isOpen())
		{
			auto assetsRoot = m_ctx.project.getAssetsPath();
			if (!relAfterAssets.empty() && std::filesystem::exists(assetsRoot / relAfterAssets))
				return assetsRoot / relAfterAssets;
			if (std::filesystem::exists(assetsRoot / p))
				return assetsRoot / p;
			if (std::filesystem::exists(assetsRoot / filename))
				return assetsRoot / filename;
		}

		std::filesystem::path sampleAssets("examples/sample-scenes/assets");
		if (!relAfterAssets.empty() && std::filesystem::exists(sampleAssets / relAfterAssets))
			return sampleAssets / relAfterAssets;
		if (std::filesystem::exists(sampleAssets / p))
			return sampleAssets / p;
		if (std::filesystem::exists(sampleAssets / filename))
			return sampleAssets / filename;

		return p;
	}

	vec2 SceneOperations::computeClusterCentroid(const ClusterInstance& cluster) const
	{
		vec2 transformCentroid(0.0f);
		size_t transformCount = 0;
		vec2 shapeCentroid(0.0f);
		size_t shapeCount = 0;
		vec2 anyShapeCentroid(0.0f);
		size_t anyShapeCount = 0;

		for (Entity e : cluster.entities)
		{
			if (m_ctx.registry->hasComponent<Transform>(e))
			{
				transformCentroid += vec2(m_ctx.registry->getComponent<Transform>(e).position);
				++transformCount;
			}
			else if (m_ctx.registry->hasComponent<Shape>(e))
			{
				const bool hasBindings = m_ctx.registry->hasComponent<ShapeParamBindings>(e) &&
										 m_ctx.registry->getComponent<ShapeParamBindings>(e).hasAnyBinding();
				if (!hasBindings)
				{
					const auto& s = m_ctx.registry->getComponent<Shape>(e);
					const vec2 p = getShapePosition(s, e);
					anyShapeCentroid += p;
					++anyShapeCount;
					if (s.distanceFieldId != DefaultShapes::SineWave)
					{
						shapeCentroid += p;
						++shapeCount;
					}
				}
			}
		}
		if (transformCount > 0)
		{
			return transformCentroid / static_cast<float>(transformCount);
		}
		if (shapeCount > 0)
		{
			return shapeCentroid / static_cast<float>(shapeCount);
		}
		if (anyShapeCount > 0)
		{
			return anyShapeCentroid / static_cast<float>(anyShapeCount);
		}
		return cluster.position;
	}

	ClusterRestData& SceneOperations::getOrCreateClusterRestData(const ClusterInstance& cluster)
	{
		auto it = m_ctx.clusterRestData.find(cluster.id);
		if (it != m_ctx.clusterRestData.end())
		{
			return it->second;
		}

		ClusterRestData data;

		std::filesystem::path path = resolveClusterPath(cluster.assetPath);
		std::ifstream file(path);
		if (file.is_open())
		{
			try
			{
				json j;
				file >> j;
				if (j.contains("entities") && j["entities"].is_array())
				{
					std::vector<vec2> positions;
					std::vector<float> rotations;
					vec2 transformCentroid(0.0f);
					size_t transformCount = 0;
					vec2 shapeCentroid(0.0f);
					size_t shapeCount = 0;
					vec2 anyShapeCentroid(0.0f);
					size_t anyShapeCount = 0;
					size_t entityIdx = 0;
					for (const auto& ej : j["entities"])
					{
						vec2 p(0.0f);
						float r = 0.0f;
						if (ej.contains("transform"))
						{
							if (ej["transform"].contains("position") && ej["transform"]["position"].is_array() &&
								ej["transform"]["position"].size() >= 2)
							{
								p.x = ej["transform"]["position"][0].get<float>();
								p.y = ej["transform"]["position"][1].get<float>();
								transformCentroid += p;
								++transformCount;
							}
							if (ej["transform"].contains("rotation") && ej["transform"]["rotation"].is_array() &&
								ej["transform"]["rotation"].size() >= 3)
							{
								r = ej["transform"]["rotation"][2].get<float>();
							}
						}
						else if (ej.contains("shape") && ej["shape"].contains("parameters") &&
								 ej["shape"]["parameters"].is_array())
						{
							const auto& sj = ej["shape"];
							const auto& params = sj["parameters"];
							const std::string typeName =
								sj.contains("type") && sj["type"].is_string() ? sj["type"].get<std::string>() : "";
							bool isSineWave = (typeName == "SineWave");
							if (typeName == "Line" && params.size() >= 4)
							{
								p.x = (params[0].get<float>() + params[2].get<float>()) * 0.5f;
								p.y = (params[1].get<float>() + params[3].get<float>()) * 0.5f;
							}
							else if (isSineWave && params.size() >= 4)
							{
								p.x = 0.0f;
								p.y = params[3].get<float>();
							}
							else if (entityIdx < cluster.entities.size() &&
									 m_ctx.registry->hasComponent<Shape>(cluster.entities[entityIdx]))
							{
								const auto& liveShape =
									m_ctx.registry->getComponent<Shape>(cluster.entities[entityIdx]);
								isSineWave = (liveShape.distanceFieldId == DefaultShapes::SineWave);
								if (const auto* customData =
										m_ctx.services->shapes().getCustomShapeData(liveShape.distanceFieldId))
								{
									int posXIdx = -1;
									int posYIdx = -1;
									bool hasNamed = false;
									Shared::findCustomShapePositionIndices(*customData, posXIdx, posYIdx, hasNamed);
									if (posXIdx >= 0 && posYIdx >= 0 && static_cast<size_t>(posXIdx) < params.size() &&
										static_cast<size_t>(posYIdx) < params.size())
									{
										p.x = params[posXIdx].get<float>();
										p.y = params[posYIdx].get<float>();
									}
									else if (!hasNamed && params.size() >= 2)
									{
										p.x = params[0].get<float>();
										p.y = params[1].get<float>();
									}
								}
								else if (params.size() >= 2)
								{
									p.x = params[0].get<float>();
									p.y = params[1].get<float>();
								}
							}
							else if (params.size() >= 2)
							{
								p.x = params[0].get<float>();
								p.y = params[1].get<float>();
							}

							if (!hasActiveShapeBindingsJson(ej))
							{
								anyShapeCentroid += p;
								++anyShapeCount;
								if (!isSineWave)
								{
									shapeCentroid += p;
									++shapeCount;
								}
							}
						}
						positions.push_back(p);
						rotations.push_back(r);

						ClusterEntityMaterialDefaults matDef;
						if (ej.contains("shape") && ej["shape"].is_object())
						{
							matDef.hasShape = true;
							matDef.shapeMaterial = static_cast<uint16_t>(ej["shape"].value("material", 0));
						}
						if (ej.contains("dot") && ej["dot"].is_object())
						{
							matDef.hasDot = true;
							matDef.dotMaterial = static_cast<uint16_t>(ej["dot"].value("materialId", 0));
						}
						if (ej.contains("textRenderer") && ej["textRenderer"].is_object())
						{
							matDef.hasText = true;
							matDef.textMaterial = static_cast<uint16_t>(ej["textRenderer"].value("material", 0));
						}
						if (ej.contains("id") && ej["id"].is_number_unsigned())
						{
							data.sourceMaterialsBySourceId[Entity{ej["id"].get<uint32_t>()}] = matDef;
						}
						data.sourceMaterialsByIndex.push_back(matDef);

						++entityIdx;
					}
					data.hasAssetMaterialDefaults = true;
					vec2 centroid(0.0f);
					if (transformCount > 0)
					{
						centroid = transformCentroid / static_cast<float>(transformCount);
					}
					else if (shapeCount > 0)
					{
						centroid = shapeCentroid / static_cast<float>(shapeCount);
					}
					else if (anyShapeCount > 0)
					{
						centroid = anyShapeCentroid / static_cast<float>(anyShapeCount);
					}
					for (const auto& p : positions)
					{
						data.restOffsets.push_back(p - centroid);
					}
					data.restRotations = std::move(rotations);
				}
			}
			catch (...)
			{
			}
		}

		// Ensure rest offsets and rotations cover all cluster entities
		if (!data.restOffsets.empty())
		{
			while (data.restOffsets.size() < cluster.entities.size())
			{
				data.restOffsets.push_back(vec2(0.0f));
			}
			while (data.restRotations.size() < cluster.entities.size())
			{
				data.restRotations.push_back(0.0f);
			}
		}
		else
		{
			// Fallback: only if asset file could not be read
			data.restOffsets.clear();
			data.restRotations.clear();
			data.sourceMaterialsBySourceId.clear();
			data.sourceMaterialsByIndex.clear();
			data.hasAssetMaterialDefaults = false;
			vec2 centroid = computeClusterCentroid(cluster);
			for (Entity e : cluster.entities)
			{
				if (m_ctx.registry->hasComponent<Transform>(e))
				{
					vec2 p(m_ctx.registry->getComponent<Transform>(e).position);
					data.restOffsets.push_back(p - centroid);
					data.restRotations.push_back(m_ctx.registry->getComponent<Transform>(e).rotation.z);
				}
				else if (m_ctx.registry->hasComponent<Shape>(e))
				{
					vec2 p = getEntityPosition(e);
					data.restOffsets.push_back(p - centroid);
					data.restRotations.push_back(0.0f);
				}
				else
				{
					data.restOffsets.push_back(vec2(0.0f));
					data.restRotations.push_back(0.0f);
				}

				ClusterEntityMaterialDefaults matDef;
				if (m_ctx.registry->hasComponent<Shape>(e))
				{
					matDef.hasShape = true;
					matDef.shapeMaterial = m_ctx.registry->getComponent<Shape>(e).material;
				}
				if (m_ctx.registry->hasComponent<Dot>(e))
				{
					matDef.hasDot = true;
					matDef.dotMaterial = static_cast<uint16_t>(m_ctx.registry->getComponent<Dot>(e).materialId);
				}
				if (m_ctx.registry->hasComponent<TextRenderer>(e))
				{
					matDef.hasText = true;
					matDef.textMaterial = m_ctx.registry->getComponent<TextRenderer>(e).material;
				}
				if (Entity srcId = cluster.getSourceEntityId(e); srcId != INVALID_ENTITY)
				{
					data.sourceMaterialsBySourceId[srcId] = matDef;
				}
				data.sourceMaterialsByIndex.push_back(matDef);
			}
		}

		auto [insIt, _] = m_ctx.clusterRestData.emplace(cluster.id, std::move(data));
		return insIt->second;
	}

	void SceneOperations::resetClusterShapeAtPosition(ClusterInstance& cluster, vec2 targetPos)
	{
		auto& restData = getOrCreateClusterRestData(cluster);
		const auto& offsets = restData.restOffsets;
		const auto& rotations = restData.restRotations;

		float cosR = std::cos(cluster.rotation);
		float sinR = std::sin(cluster.rotation);

		cluster.position = targetPos;

		for (size_t i = 0; i < cluster.entities.size(); ++i)
		{
			Entity e = cluster.entities[i];
			vec2 rel = (i < offsets.size()) ? offsets[i] : vec2(0.0f);
			vec2 rotated = vec2(rel.x * cosR - rel.y * sinR, rel.x * sinR + rel.y * cosR);
			vec2 worldPos = targetPos + rotated;
			float relRot = (i < rotations.size()) ? rotations[i] : 0.0f;

			if (m_ctx.registry->hasComponent<Transform>(e))
			{
				auto& t = m_ctx.registry->getComponent<Transform>(e);
				t.position.x = worldPos.x;
				t.position.y = worldPos.y;
				t.position.z = 0.0f;
				t.rotation.z = relRot + cluster.rotation;
				m_ctx.registry->setComponentDirty(t);
			}

			if (m_ctx.registry->hasComponent<RigidBody2D>(e))
			{
				auto& rb = m_ctx.registry->getComponent<RigidBody2D>(e);
				rb.velocity = vec2(0.0f);
				m_ctx.simulation2D->setPosition(rb.simulationId, worldPos);
				m_ctx.simulation2D->setVelocity(rb.simulationId, vec2(0.0f));
				m_ctx.registry->setComponentDirty(rb);
			}

			if (m_ctx.registry->hasComponent<Shape>(e))
			{
				auto& s = m_ctx.registry->getComponent<Shape>(e);
				const bool posBound =
					m_ctx.registry->hasComponent<ShapeParamBindings>(e) &&
					Shared::areShapePositionParamsBound(s, m_ctx.registry->getComponent<ShapeParamBindings>(e),
														m_ctx.services->shapes());
				if (!posBound)
				{
					vec2 currentPos = getShapePosition(s, e);
					vec2 delta = worldPos - currentPos;
					offsetShapeParameters(s, delta);
					m_ctx.registry->setComponentDirty(s);
				}
			}
			cluster.clearOverride(e, ClusterOverrideFlag::Position | ClusterOverrideFlag::Rotation);
		}

		ShapeBindingSystem::update(*m_ctx.registry);
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
	}

	void SceneOperations::resetClusterShapeAtCurrentCentroid(ClusterInstance& cluster)
	{
		resetClusterShapeAtPosition(cluster, computeClusterCentroid(cluster));
	}

	void SceneOperations::setClusterPosition(uint32_t cId, vec2 newPos)
	{
		auto* c = m_ctx.services->clusters().getById(cId);
		if (!c)
			return;

		vec2 delta = newPos - c->position;
		c->position = newPos;

		for (Entity e : c->entities)
		{
			if (m_ctx.registry->hasComponent<Transform>(e))
			{
				auto& t = m_ctx.registry->getComponent<Transform>(e);
				t.position.x += delta.x;
				t.position.y += delta.y;
				m_ctx.registry->setComponentDirty(t);
				if (m_ctx.registry->hasComponent<RigidBody2D>(e))
				{
					auto& rb = m_ctx.registry->getComponent<RigidBody2D>(e);
					m_ctx.simulation2D->setPosition(rb.simulationId, vec2(t.position));
					m_ctx.simulation2D->setVelocity(rb.simulationId, vec2(0.0f));
					rb.velocity = vec2(0.0f);
					m_ctx.registry->setComponentDirty(rb);
				}
			}
			if (m_ctx.registry->hasComponent<Shape>(e))
			{
				auto& s = m_ctx.registry->getComponent<Shape>(e);
				const bool posBound =
					m_ctx.registry->hasComponent<ShapeParamBindings>(e) &&
					Shared::areShapePositionParamsBound(s, m_ctx.registry->getComponent<ShapeParamBindings>(e),
														m_ctx.services->shapes());
				if (!posBound)
				{
					offsetShapeParameters(s, delta);
					m_ctx.registry->setComponentDirty(s);
				}
			}
		}
		ShapeBindingSystem::update(*m_ctx.registry);
	}

	bool SceneOperations::reloadCluster(uint32_t clusterId, bool markSceneDirty)
	{
		if (!m_ctx.services)
		{
			return false;
		}
		auto* cluster = m_ctx.services->clusters().getById(clusterId);
		if (!cluster || cluster->assetPath.empty())
		{
			return false;
		}

		std::filesystem::path resolved = resolveClusterPath(cluster->assetPath);
		if (!std::filesystem::exists(resolved))
		{
			Logger::error("[SceneEditor] Cannot reload cluster " + cluster->name + ": asset file not found at " +
						  cluster->assetPath);
			return false;
		}

		const std::string originalAssetPath = cluster->assetPath;
		std::unordered_set<Entity> oldClusterEntities(cluster->entities.begin(), cluster->entities.end());
		std::string resolvedStr = resolved.string();
		std::unordered_map<Entity, Entity> oldToNew;
		if (!m_ctx.services->clusters().reloadInstance(clusterId, resolvedStr, &oldToNew))
		{
			return false;
		}
		cluster = m_ctx.services->clusters().getById(clusterId);
		if (cluster)
		{
			cluster->assetPath = originalAssetPath;
		}

		// Remap selection and editor groups onto the newly spawned cluster entities
		if (oldClusterEntities.count(m_ctx.selectedEntity))
		{
			auto it = oldToNew.find(m_ctx.selectedEntity);
			m_ctx.selectedEntity = (it != oldToNew.end()) ? it->second : INVALID_ENTITY;
		}
		{
			std::unordered_set<Entity> updatedSelection;
			for (Entity e : m_ctx.selectedEntities)
			{
				if (oldClusterEntities.count(e))
				{
					if (auto it = oldToNew.find(e); it != oldToNew.end())
						updatedSelection.insert(it->second);
				}
				else
				{
					updatedSelection.insert(e);
				}
			}
			m_ctx.selectedEntities = std::move(updatedSelection);
		}
		if (m_ctx.selectedEntity != INVALID_ENTITY && m_ctx.registry->isEntityDestroyed(m_ctx.selectedEntity))
		{
			m_ctx.selectedEntity = m_ctx.selectedEntities.empty() ? INVALID_ENTITY : *m_ctx.selectedEntities.begin();
		}
		for (auto& group : m_ctx.groups)
		{
			std::vector<Entity> updatedEntities;
			updatedEntities.reserve(group.entities.size());
			for (Entity e : group.entities)
			{
				if (oldClusterEntities.count(e))
				{
					if (auto it = oldToNew.find(e); it != oldToNew.end())
						updatedEntities.push_back(it->second);
				}
				else
				{
					updatedEntities.push_back(e);
				}
			}
			group.entities = std::move(updatedEntities);
		}

		// Clear cached rest data so it's recomputed fresh from the updated file
		m_ctx.clusterRestData.erase(clusterId);
		ShapeBindingSystem::update(*m_ctx.registry);
		syncAllConstraintsClusterMembership();

		std::error_code ec;
		auto writeTime = std::filesystem::last_write_time(resolved, ec);
		if (!ec)
		{
			m_ctx.clusterAssetWriteTimes[ShapeService::normalizePath(resolvedStr)] = writeTime;
		}

		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		if (!markSceneDirty && !m_ctx.isSceneDirty && !m_undoHistory.isDirty())
		{
			refreshMissingAssets(false);
			resetUndoBaseline(false);
		}
		else
		{
			m_ctx.isSceneDirty = true;
			m_pendingUndoSync = true;
			refreshMissingAssets(false);
		}
		Logger::log("[SceneEditor] Reloaded cluster " + (cluster ? cluster->name : std::to_string(clusterId)) +
					" from " + resolvedStr);
		return true;
	}

	int SceneOperations::reloadClustersFromAsset(const std::string& assetPath, bool markSceneDirty)
	{
		if (!m_ctx.services)
		{
			return 0;
		}
		std::filesystem::path resolved = resolveClusterPath(assetPath);
		std::filesystem::path resolvedP =
			std::filesystem::exists(resolved) ? resolved : std::filesystem::path(assetPath);
		std::string targetFilename = resolvedP.filename().string();
		std::string targetStem = resolvedP.stem().string();

		std::vector<uint32_t> toReload;
		for (const auto& c : m_ctx.services->clusters().getAll())
		{
			std::filesystem::path cp(c.assetPath);
			if (cp == resolvedP || cp.filename().string() == targetFilename || c.type == targetStem)
			{
				toReload.push_back(c.id);
			}
		}

		int count = 0;
		for (uint32_t id : toReload)
		{
			if (reloadCluster(id, markSceneDirty))
			{
				count++;
			}
		}

		std::error_code ec;
		if (std::filesystem::exists(resolvedP, ec))
		{
			auto writeTime = std::filesystem::last_write_time(resolvedP, ec);
			if (!ec)
			{
				m_ctx.clusterAssetWriteTimes[ShapeService::normalizePath(resolvedP.string())] = writeTime;
			}
		}

		return count;
	}

	int SceneOperations::reloadAllClusters()
	{
		if (!m_ctx.services)
		{
			return 0;
		}
		std::vector<uint32_t> allIds;
		for (const auto& c : m_ctx.services->clusters().getAll())
		{
			if (!c.assetPath.empty())
			{
				allIds.push_back(c.id);
			}
		}
		int count = 0;
		for (uint32_t id : allIds)
		{
			if (reloadCluster(id))
			{
				count++;
			}
		}
		Logger::log("[SceneEditor] Reloaded " + std::to_string(count) + " cluster(s) from asset files.");
		return count;
	}

	bool SceneOperations::reloadCustomShape(const std::string& assetPath)
	{
		if (!m_ctx.services)
		{
			return false;
		}
		if (m_ctx.services->shapes().reloadCustomShape(assetPath))
		{
			const auto* customData = m_ctx.services->shapes().getCustomShapeData(assetPath);
			if (customData)
			{
				notifyShapeReloaded(customData->id);
			}
			else
			{
				m_ctx.worldRenderContext->shapesNeedUpdate = true;
				m_ctx.uiRenderContext->shapesNeedUpdate = true;
			}
			return true;
		}
		return false;
	}

	void SceneOperations::notifyShapeReloaded(ShapeId id)
	{
		if (!m_ctx.registry)
		{
			return;
		}

		bool anyEntityUpdated = false;
		for (Entity e = 0; e < m_ctx.registry->getEntityCount(); ++e)
		{
			if (m_ctx.registry->isEntityValid(e) && m_ctx.registry->hasComponent<Shape>(e))
			{
				auto& s = m_ctx.registry->getComponent<Shape>(e);
				if (s.distanceFieldId == id)
				{
					m_ctx.registry->setComponentDirty(s);
					anyEntityUpdated = true;
				}
			}
			if (m_ctx.registry->isEntityValid(e) && m_ctx.registry->hasComponent<UIShape>(e))
			{
				auto& s = m_ctx.registry->getComponent<UIShape>(e);
				if (s.distanceFieldId == id)
				{
					m_ctx.registry->setComponentDirty(s);
					anyEntityUpdated = true;
				}
			}
		}

		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.uiRenderContext->shapesNeedUpdate = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;

		if (m_ctx.services)
		{
			if (const auto* customData = m_ctx.services->shapes().getCustomShapeData(id))
			{
				Logger::log("[SceneEditor] Hot-reloaded custom shape: " + customData->filePath);
			}
		}
	}

	EditorGroup* SceneOperations::findGroup(uint32_t gId)
	{
		return m_ctx.findGroup(gId);
	}

	EditorGroup& SceneOperations::createGroup(const std::string& name)
	{
		EditorGroup g;
		g.id = m_ctx.nextGroupId++;
		g.name = name;
		m_ctx.groups.push_back(std::move(g));
		selectGroup(m_ctx.groups.back().id);
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		return m_ctx.groups.back();
	}

	void SceneOperations::groupSelected()
	{
		if (m_ctx.selectedEntities.empty() && m_ctx.selectedClusterIds.empty())
			return;

		EditorGroup group;
		group.id = m_ctx.nextGroupId++;
		group.name = "Group " + std::to_string(group.id);

		// Remove selected items from any existing groups
		for (auto& g : m_ctx.groups)
		{
			for (Entity e : m_ctx.selectedEntities)
			{
				auto it = std::find(g.entities.begin(), g.entities.end(), e);
				if (it != g.entities.end())
					g.entities.erase(it);
			}
			for (uint32_t cId : m_ctx.selectedClusterIds)
			{
				auto it = std::find(g.clusterIds.begin(), g.clusterIds.end(), cId);
				if (it != g.clusterIds.end())
					g.clusterIds.erase(it);
			}
		}

		for (Entity e : m_ctx.selectedEntities)
		{
			auto* c = m_ctx.services->clusters().getClusterForEntity(e);
			if (c)
			{
				if (std::find(group.clusterIds.begin(), group.clusterIds.end(), c->id) == group.clusterIds.end())
				{
					group.clusterIds.push_back(c->id);
				}
			}
			else
			{
				if (std::find(group.entities.begin(), group.entities.end(), e) == group.entities.end())
				{
					group.entities.push_back(e);
				}
			}
		}
		for (uint32_t cId : m_ctx.selectedClusterIds)
		{
			if (std::find(group.clusterIds.begin(), group.clusterIds.end(), cId) == group.clusterIds.end())
			{
				group.clusterIds.push_back(cId);
			}
		}

		m_ctx.groups.push_back(std::move(group));
		selectGroup(m_ctx.groups.back().id);
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		Logger::log("[SceneEditor] Grouped selected items into: " + m_ctx.groups.back().name);
	}

	void SceneOperations::ungroupSelected()
	{
		if (m_ctx.selectedGroupId != 0)
		{
			auto it = std::find_if(m_ctx.groups.begin(), m_ctx.groups.end(),
								   [this](const EditorGroup& g) { return g.id == m_ctx.selectedGroupId; });
			if (it != m_ctx.groups.end())
			{
				Logger::log("[SceneEditor] Ungrouped: " + it->name);
				m_ctx.groups.erase(it);
				m_ctx.selectedGroupId = 0;
				m_ctx.isSceneDirty = true;
				m_pendingUndoSync = true;
			}
		}
	}

	bool SceneOperations::canGroupSelected() const
	{
		return (m_ctx.selectedEntities.size() + m_ctx.selectedClusterIds.size() > 0);
	}

	bool SceneOperations::canConvertGroupToCluster(uint32_t gId) const
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return false;
		}
		const auto* g = m_ctx.findGroup(gId);
		if (!g)
		{
			return false;
		}
		const Entity camEntity = m_ctx.services->render().getCameraEntity();
		for (Entity e : g->entities)
		{
			if (e != INVALID_ENTITY && e != camEntity && m_ctx.registry->isEntityAlive(e) &&
				!m_ctx.services->serialization().isBlacklisted(e) && !isPureConstraintEntity(*m_ctx.registry, e))
			{
				return true;
			}
		}
		for (uint32_t cId : g->clusterIds)
		{
			const auto* c = m_ctx.services->clusters().getById(cId);
			if (!c)
			{
				continue;
			}
			for (Entity e : c->entities)
			{
				if (e != INVALID_ENTITY && e != camEntity && m_ctx.registry->isEntityAlive(e) &&
					!m_ctx.services->serialization().isBlacklisted(e) && !isPureConstraintEntity(*m_ctx.registry, e))
				{
					return true;
				}
			}
		}
		return false;
	}

	void SceneOperations::requestConvertGroupToCluster(uint32_t gId)
	{
		if (m_ctx.isSimulating || !canConvertGroupToCluster(gId))
		{
			return;
		}
		const auto* g = m_ctx.findGroup(gId);
		if (!g)
		{
			return;
		}
		const std::string defaultName = sanitizeClusterFileName(g->name);
		std::snprintf(m_ctx.convertGroupClusterNameBuf, sizeof(m_ctx.convertGroupClusterNameBuf), "%s",
					  defaultName.c_str());
		m_ctx.convertGroupTargetId = gId;
		m_ctx.convertGroupReplaceInScene = true;
		m_ctx.convertGroupOpenInEditor = false;
		m_ctx.openConvertGroupToClusterModal = true;
	}

	std::filesystem::path SceneOperations::resolveUniqueClusterAssetPath(std::string name) const
	{
		const std::string sanitized = sanitizeClusterFileName(std::move(name));
		std::filesystem::path targetDir = m_ctx.project.isOpen()
											  ? m_ctx.project.getAssetsPath()
											  : std::filesystem::path("examples/sample-scenes/assets");
		std::filesystem::path finalPath = targetDir / (sanitized + ".weirdcluster");
		int counter = 1;
		while (std::filesystem::exists(finalPath))
		{
			finalPath = targetDir / (sanitized + "_" + std::to_string(counter++) + ".weirdcluster");
		}
		return finalPath;
	}

	std::filesystem::path SceneOperations::convertGroupToCluster(uint32_t gId, const std::string& clusterName,
																 bool replaceInScene)
	{
		if (m_ctx.isSimulating || m_ctx.scene == nullptr || m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return {};
		}
		const auto* g = m_ctx.findGroup(gId);
		if (!g)
		{
			return {};
		}

		const std::string groupName = g->name;
		const std::vector<uint32_t> clusterIdsCopy = g->clusterIds;
		const std::vector<Entity> entitiesCopy = g->entities;
		const Entity camEntity = m_ctx.services->render().getCameraEntity();

		std::unordered_set<Entity> includedSet;
		std::vector<Entity> includedEntities;
		std::unordered_map<Entity, std::string> preferredLocalNames;

		auto tryInclude = [&](Entity e)
		{
			if (e == INVALID_ENTITY || e == camEntity || !m_ctx.registry->isEntityAlive(e) ||
				m_ctx.services->serialization().isBlacklisted(e) || isPureConstraintEntity(*m_ctx.registry, e))
			{
				return;
			}
			if (includedSet.insert(e).second)
			{
				includedEntities.push_back(e);
			}
		};

		for (uint32_t cId : clusterIdsCopy)
		{
			const auto* c = m_ctx.services->clusters().getById(cId);
			if (!c)
			{
				continue;
			}
			for (const auto& [localName, ent] : c->localNames)
			{
				if (!localName.empty() && ent != INVALID_ENTITY)
				{
					preferredLocalNames.emplace(ent, localName);
				}
			}
			for (Entity e : c->entities)
			{
				tryInclude(e);
			}
		}
		for (Entity e : entitiesCopy)
		{
			tryInclude(e);
		}

		if (includedEntities.empty())
		{
			return {};
		}

		flushDesignPhysicsSync();

		// Compute group centroid matching ClusterService::instantiate conventions
		vec2 transformCentroid(0.0f);
		size_t transformCount = 0;
		vec2 boundedShapeCentroid(0.0f);
		size_t boundedShapeCount = 0;
		vec2 anyShapeCentroid(0.0f);
		size_t anyShapeCount = 0;
		for (Entity e : includedEntities)
		{
			if (m_ctx.registry->hasComponent<Transform>(e))
			{
				transformCentroid += vec2(m_ctx.registry->getComponent<Transform>(e).position);
				++transformCount;
			}
			else if (m_ctx.registry->hasComponent<Shape>(e))
			{
				const bool hasBindings = m_ctx.registry->hasComponent<ShapeParamBindings>(e) &&
										 m_ctx.registry->getComponent<ShapeParamBindings>(e).hasAnyBinding();
				if (!hasBindings)
				{
					const auto& s = m_ctx.registry->getComponent<Shape>(e);
					const vec2 p = getShapePosition(s, e);
					anyShapeCentroid += p;
					++anyShapeCount;
					if (s.distanceFieldId != DefaultShapes::SineWave)
					{
						boundedShapeCentroid += p;
						++boundedShapeCount;
					}
				}
			}
		}

		vec2 groupCentroid(0.0f);
		if (transformCount > 0)
		{
			groupCentroid = transformCentroid / static_cast<float>(transformCount);
		}
		else if (boundedShapeCount > 0)
		{
			groupCentroid = boundedShapeCentroid / static_cast<float>(boundedShapeCount);
		}
		else if (anyShapeCount > 0)
		{
			groupCentroid = anyShapeCentroid / static_cast<float>(anyShapeCount);
		}

		const std::filesystem::path finalPath = resolveUniqueClusterAssetPath(clusterName);
		std::error_code ec;
		std::filesystem::create_directories(finalPath.parent_path(), ec);

		nlohmann::json sceneJson = SceneSerializer::serializeToJson(*m_ctx.scene, finalPath.string());

		// First pass: assign compact 1-based IDs to all included entities
		std::unordered_map<uint32_t, uint32_t> idRemap;
		uint32_t nextId = 1;
		if (sceneJson.contains("entities") && sceneJson["entities"].is_array())
		{
			for (const auto& ej : sceneJson["entities"])
			{
				if (!ej.contains("id") || !ej["id"].is_number_unsigned())
				{
					continue;
				}
				const uint32_t origId = ej["id"].get<uint32_t>();
				if (includedSet.count(Entity{origId}))
				{
					idRemap[origId] = nextId++;
				}
			}
		}

		nlohmann::json outJson;
		outJson["version"] = 2;
		outJson["camera"] = {
			{"position", {0.0f, 0.0f, 35.0f}}, {"rotation", {0.0f, 0.0f, -1.0f}}, {"scale", {1.0f, 1.0f, 1.0f}}};

		// Second pass: emit recentered, remapped entities
		nlohmann::json outEntities = nlohmann::json::array();
		struct ShapeOrderRef
		{
			size_t outIdx = 0;
			uint16_t layer = 0;
			int32_t order = 0;
		};
		std::vector<ShapeOrderRef> shapeOrders;

		if (sceneJson.contains("entities") && sceneJson["entities"].is_array())
		{
			for (auto ej : sceneJson["entities"])
			{
				if (!ej.contains("id") || !ej["id"].is_number_unsigned())
				{
					continue;
				}
				const uint32_t origId = ej["id"].get<uint32_t>();
				auto mapIt = idRemap.find(origId);
				if (mapIt == idRemap.end())
				{
					continue;
				}
				const Entity origEnt{origId};
				ej["id"] = mapIt->second;

				if (ej.contains("transform") && ej["transform"].contains("position") &&
					ej["transform"]["position"].is_array() && ej["transform"]["position"].size() >= 2)
				{
					ej["transform"]["position"][0] = ej["transform"]["position"][0].get<float>() - groupCentroid.x;
					ej["transform"]["position"][1] = ej["transform"]["position"][1].get<float>() - groupCentroid.y;
				}

				if (ej.contains("rigidBody2D"))
				{
					auto& rbj = ej["rigidBody2D"];
					if (rbj.contains("physicsPosition") && rbj["physicsPosition"].is_array() &&
						rbj["physicsPosition"].size() >= 2)
					{
						rbj["physicsPosition"][0] = rbj["physicsPosition"][0].get<float>() - groupCentroid.x;
						rbj["physicsPosition"][1] = rbj["physicsPosition"][1].get<float>() - groupCentroid.y;
					}
					rbj["velocity"] = {0.0f, 0.0f};
				}

				bool hasRemainingBinding = false;
				if (ej.contains("shapeParamBindings") && ej["shapeParamBindings"].is_array())
				{
					nlohmann::json filteredBindings = nlohmann::json::array();
					for (auto bj : ej["shapeParamBindings"])
					{
						bool keep = true;
						if (bj.contains("entityA") && bj["entityA"].is_number_unsigned())
						{
							auto itA = idRemap.find(bj["entityA"].get<uint32_t>());
							if (itA == idRemap.end())
							{
								keep = false;
							}
							else
							{
								bj["entityA"] = itA->second;
							}
						}
						if (keep && bj.contains("entityB") && bj["entityB"].is_number_unsigned())
						{
							auto itB = idRemap.find(bj["entityB"].get<uint32_t>());
							if (itB == idRemap.end())
							{
								keep = false;
							}
							else
							{
								bj["entityB"] = itB->second;
							}
						}
						if (keep)
						{
							filteredBindings.push_back(std::move(bj));
						}
					}
					if (filteredBindings.empty())
					{
						ej.erase("shapeParamBindings");
					}
					else
					{
						hasRemainingBinding = true;
						ej["shapeParamBindings"] = std::move(filteredBindings);
					}
				}

				if (ej.contains("shape") && ej["shape"].is_object())
				{
					if (!hasRemainingBinding && m_ctx.registry->hasComponent<Shape>(origEnt))
					{
						Shape shifted = m_ctx.registry->getComponent<Shape>(origEnt);
						Shared::offsetShapeParameters(shifted, m_ctx.services->shapes(), -groupCentroid);
						ej["shape"]["parameters"] = nlohmann::json(shifted.parameters);
					}
					const uint16_t layer = static_cast<uint16_t>(ej["shape"].value("layer", 0));
					const int32_t order = ej["shape"].value("order", 0);
					shapeOrders.push_back({outEntities.size(), layer, order});
				}

				outEntities.push_back(std::move(ej));
			}
		}

		// Normalize shape.order per layer (0, 1, 2, ...)
		std::stable_sort(shapeOrders.begin(), shapeOrders.end(),
						 [](const ShapeOrderRef& a, const ShapeOrderRef& b)
						 {
							 if (a.layer != b.layer)
							 {
								 return a.layer < b.layer;
							 }
							 return a.order < b.order;
						 });
		std::unordered_map<uint16_t, int32_t> nextOrderByLayer;
		for (const auto& ref : shapeOrders)
		{
			outEntities[ref.outIdx]["shape"]["order"] = nextOrderByLayer[ref.layer]++;
		}
		outJson["entities"] = std::move(outEntities);

		// Remap & deduplicate local names
		nlohmann::json outNames = nlohmann::json::array();
		std::unordered_set<std::string> usedNames;
		for (Entity origEnt : includedEntities)
		{
			auto mapIt = idRemap.find(origEnt.id);
			if (mapIt == idRemap.end())
			{
				continue;
			}
			std::string baseName;
			auto prefIt = preferredLocalNames.find(origEnt);
			if (prefIt != preferredLocalNames.end())
			{
				baseName = prefIt->second;
			}
			else
			{
				baseName = m_ctx.services->names().getName(origEnt);
			}
			if (baseName.empty())
			{
				continue;
			}
			std::string uniqueName = baseName;
			int suffix = 2;
			while (!usedNames.insert(uniqueName).second)
			{
				uniqueName = baseName + "_" + std::to_string(suffix++);
			}
			outNames.push_back({{"name", uniqueName}, {"entityId", mapIt->second}});
		}
		outJson["names"] = std::move(outNames);

		// Remap entityTags
		nlohmann::json outTags = nlohmann::json::array();
		if (sceneJson.contains("entityTags") && sceneJson["entityTags"].is_array())
		{
			for (const auto& item : sceneJson["entityTags"])
			{
				if (!item.contains("entityId") || !item["entityId"].is_number_unsigned() || !item.contains("tags"))
				{
					continue;
				}
				auto mapIt = idRemap.find(item["entityId"].get<uint32_t>());
				if (mapIt != idRemap.end())
				{
					outTags.push_back({{"entityId", mapIt->second}, {"tags", item["tags"]}});
				}
			}
		}
		outJson["entityTags"] = std::move(outTags);

		// Filter & remap physics constraints where both endpoints belong to the group
		nlohmann::json outDistConstraints = nlohmann::json::array();
		nlohmann::json outSprings = nlohmann::json::array();
		if (sceneJson.contains("physics") && sceneJson["physics"].is_object())
		{
			const auto& phys = sceneJson["physics"];
			if (phys.contains("distanceConstraints") && phys["distanceConstraints"].is_array())
			{
				for (const auto& dcj : phys["distanceConstraints"])
				{
					if (!dcj.contains("entityA") || !dcj.contains("entityB"))
					{
						continue;
					}
					auto itA = idRemap.find(dcj["entityA"].get<uint32_t>());
					auto itB = idRemap.find(dcj["entityB"].get<uint32_t>());
					if (itA != idRemap.end() && itB != idRemap.end())
					{
						outDistConstraints.push_back({{"entity", nextId++},
													  {"entityA", itA->second},
													  {"entityB", itB->second},
													  {"distance", dcj.value("distance", 1.0f)}});
					}
				}
			}
			if (phys.contains("springs") && phys["springs"].is_array())
			{
				for (const auto& spj : phys["springs"])
				{
					if (!spj.contains("entityA") || !spj.contains("entityB"))
					{
						continue;
					}
					auto itA = idRemap.find(spj["entityA"].get<uint32_t>());
					auto itB = idRemap.find(spj["entityB"].get<uint32_t>());
					if (itA != idRemap.end() && itB != idRemap.end())
					{
						outSprings.push_back({{"entity", nextId++},
											  {"entityA", itA->second},
											  {"entityB", itB->second},
											  {"distance", spj.value("distance", 1.0f)},
											  {"k", spj.value("k", 0.15f)}});
					}
				}
			}
		}
		outJson["physics"] = {{"distanceConstraints", std::move(outDistConstraints)},
							  {"springs", std::move(outSprings)}};

		std::ofstream outFile(finalPath);
		if (!outFile.is_open())
		{
			Logger::error("[SceneEditor] Failed to write cluster asset: " + finalPath.string());
			return {};
		}
		outFile << outJson.dump(2);
		outFile.close();

		m_ctx.project.scanAssets();
		auto writeTime = std::filesystem::last_write_time(finalPath, ec);
		if (!ec)
		{
			m_ctx.clusterAssetWriteTimes[ShapeService::normalizePath(finalPath.string())] = writeTime;
		}

		if (replaceInScene)
		{
			auto git = std::find_if(m_ctx.groups.begin(), m_ctx.groups.end(),
									[gId](const EditorGroup& grp) { return grp.id == gId; });
			if (git != m_ctx.groups.end())
			{
				m_ctx.groups.erase(git);
			}
			if (m_ctx.selectedGroupId == gId)
			{
				m_ctx.selectedGroupId = 0;
			}

			for (uint32_t cId : clusterIdsCopy)
			{
				removeClusterFromAllGroups(cId);
				m_ctx.clusterRestData.erase(cId);
				if (const auto* cluster = m_ctx.services->clusters().getById(cId))
				{
					for (Entity member : cluster->entities)
					{
						ShapeBindingSystem::clearReferencesToEntity(*m_ctx.registry, member);
					}
				}
				m_ctx.services->clusters().destroyCluster(cId);
			}

			std::unordered_set<Entity> entitiesToDestroy(entitiesCopy.begin(), entitiesCopy.end());
			if (auto springArray = m_ctx.registry->getComponentArray<Spring>())
			{
				for (size_t i = 0; i < springArray->getSize(); ++i)
				{
					auto& sp = springArray->getDataAtIdx(i);
					if (entitiesToDestroy.count(sp.entityA) || entitiesToDestroy.count(sp.entityB))
					{
						Entity spEnt = springArray->getEntityAtIdx(i);
						if (!entitiesToDestroy.count(spEnt) && !m_ctx.registry->isEntityDestroyed(spEnt))
						{
							m_ctx.services->names().removeName(spEnt);
							m_ctx.services->tags().removeAllTags(spEnt);
							m_ctx.registry->destroyEntity(spEnt);
						}
					}
				}
			}
			if (auto dcArray = m_ctx.registry->getComponentArray<DistanceConstraint>())
			{
				for (size_t i = 0; i < dcArray->getSize(); ++i)
				{
					auto& dc = dcArray->getDataAtIdx(i);
					if (entitiesToDestroy.count(dc.entityA) || entitiesToDestroy.count(dc.entityB))
					{
						Entity dcEnt = dcArray->getEntityAtIdx(i);
						if (!entitiesToDestroy.count(dcEnt) && !m_ctx.registry->isEntityDestroyed(dcEnt))
						{
							m_ctx.services->names().removeName(dcEnt);
							m_ctx.services->tags().removeAllTags(dcEnt);
							m_ctx.registry->destroyEntity(dcEnt);
						}
					}
				}
			}
			for (Entity e : entitiesToDestroy)
			{
				if (e == INVALID_ENTITY || e == camEntity || m_ctx.registry->isEntityDestroyed(e))
				{
					continue;
				}
				removeFromAllGroups(e);
				ShapeBindingSystem::clearReferencesToEntity(*m_ctx.registry, e);
				m_ctx.services->names().removeName(e);
				m_ctx.services->tags().removeAllTags(e);
				m_ctx.registry->destroyEntity(e);
			}

			m_ctx.registry->freeRemovedComponents();

			auto& newCluster = m_ctx.services->clusters().instantiate(finalPath.string(), groupCentroid, 0.0f,
																	  makeUniqueClusterName(groupName));
			const uint32_t newClusterId = newCluster.id;
			ShapeBindingSystem::update(*m_ctx.registry);
			syncAllConstraintsClusterMembership();
			flushDesignPhysicsSync();

			m_ctx.worldRenderContext->shapesNeedUpdate = true;
			m_ctx.uiRenderContext->shapesNeedUpdate = true;
			selectCluster(newClusterId, false);
			m_ctx.isSceneDirty = true;
			m_pendingUndoSync = true;
		}

		Logger::log("[SceneEditor] Converted group '" + groupName + "' to cluster asset: " + finalPath.string());
		return finalPath;
	}

	bool SceneOperations::isEntityInAnyGroup(Entity e) const
	{
		for (const auto& g : m_ctx.groups)
		{
			if (std::find(g.entities.begin(), g.entities.end(), e) != g.entities.end())
				return true;
		}
		return false;
	}

	bool SceneOperations::isClusterInAnyGroup(uint32_t cId) const
	{
		for (const auto& g : m_ctx.groups)
		{
			if (std::find(g.clusterIds.begin(), g.clusterIds.end(), cId) != g.clusterIds.end())
				return true;
		}
		return false;
	}

	void SceneOperations::addEntityToGroup(uint32_t gId, Entity e)
	{
		auto* c = m_ctx.services->clusters().getClusterForEntity(e);
		if (c)
		{
			addClusterToGroup(gId, c->id);
			return;
		}
		removeFromAllGroups(e);
		auto* target = findGroup(gId);
		if (target)
		{
			if (std::find(target->entities.begin(), target->entities.end(), e) == target->entities.end())
			{
				target->entities.push_back(e);
				m_ctx.isSceneDirty = true;
				m_pendingUndoSync = true;
			}
		}
	}

	void SceneOperations::addClusterToGroup(uint32_t gId, uint32_t cId)
	{
		removeClusterFromAllGroups(cId);
		auto* target = findGroup(gId);
		if (target)
		{
			if (std::find(target->clusterIds.begin(), target->clusterIds.end(), cId) == target->clusterIds.end())
			{
				target->clusterIds.push_back(cId);
				m_ctx.isSceneDirty = true;
				m_pendingUndoSync = true;
			}
		}
	}

	void SceneOperations::removeFromAllGroups(Entity e)
	{
		for (auto& g : m_ctx.groups)
		{
			auto it = std::find(g.entities.begin(), g.entities.end(), e);
			if (it != g.entities.end())
			{
				g.entities.erase(it);
				m_ctx.isSceneDirty = true;
				m_pendingUndoSync = true;
			}
		}
	}

	void SceneOperations::removeClusterFromAllGroups(uint32_t cId)
	{
		for (auto& g : m_ctx.groups)
		{
			auto it = std::find(g.clusterIds.begin(), g.clusterIds.end(), cId);
			if (it != g.clusterIds.end())
			{
				g.clusterIds.erase(it);
				m_ctx.isSceneDirty = true;
				m_pendingUndoSync = true;
			}
		}
	}

	void SceneOperations::cleanGroups()
	{
		for (auto& g : m_ctx.groups)
		{
			g.entities.erase(std::remove_if(g.entities.begin(), g.entities.end(),
											[this](Entity e) { return !m_ctx.registry->isEntityAlive(e); }),
							 g.entities.end());

			g.clusterIds.erase(std::remove_if(g.clusterIds.begin(), g.clusterIds.end(), [this](uint32_t cId)
											  { return m_ctx.services->clusters().getById(cId) == nullptr; }),
							   g.clusterIds.end());
		}
	}

	void SceneOperations::syncConstraintClusterMembership(Entity constraintEnt, Entity entA, Entity entB)
	{
		if (entA == INVALID_ENTITY || entB == INVALID_ENTITY)
			return;

		auto* clusterA = m_ctx.services->clusters().getClusterForEntity(entA);
		auto* clusterB = m_ctx.services->clusters().getClusterForEntity(entB);
		auto* currentCluster = m_ctx.services->clusters().getClusterForEntity(constraintEnt);

		if (clusterA && clusterA == clusterB)
		{
			if (currentCluster != clusterA)
			{
				if (currentCluster)
				{
					auto it =
						std::find(currentCluster->entities.begin(), currentCluster->entities.end(), constraintEnt);
					if (it != currentCluster->entities.end())
						currentCluster->entities.erase(it);
				}
				if (std::find(clusterA->entities.begin(), clusterA->entities.end(), constraintEnt) ==
					clusterA->entities.end())
				{
					clusterA->entities.push_back(constraintEnt);
				}
			}
		}
		else if (currentCluster)
		{
			auto it = std::find(currentCluster->entities.begin(), currentCluster->entities.end(), constraintEnt);
			if (it != currentCluster->entities.end())
				currentCluster->entities.erase(it);
		}
	}

	void SceneOperations::syncAllConstraintsClusterMembership()
	{
		auto springArray = m_ctx.registry->getComponentArray<Spring>();
		if (springArray)
		{
			for (size_t i = 0; i < springArray->getSize(); ++i)
			{
				Entity spEnt = springArray->getEntityAtIdx(i);
				auto& sp = springArray->getDataAtIdx(i);
				syncConstraintClusterMembership(spEnt, sp.entityA, sp.entityB);
			}
		}

		auto dcArray = m_ctx.registry->getComponentArray<DistanceConstraint>();
		if (dcArray)
		{
			for (size_t i = 0; i < dcArray->getSize(); ++i)
			{
				Entity dcEnt = dcArray->getEntityAtIdx(i);
				auto& dc = dcArray->getDataAtIdx(i);
				syncConstraintClusterMembership(dcEnt, dc.entityA, dc.entityB);
			}
		}
	}

} // namespace WeirdEngine::Tools::SceneEd
