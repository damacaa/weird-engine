#include "weird-engine/SceneSerializer.h"
#include "weird-engine/CompactJson.h"
#include "weird-engine/Scene.h"

#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-physics/components/DistanceConstraint.h"

#include "weird-physics/components/RigidBody.h"
#include "weird-physics/components/Spring.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/components/SDFRenderer.h"
#include "weird-renderer/components/Shape.h"
#include "weird-renderer/components/TextRenderer.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json/json.h>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace WeirdEngine
{
	nlohmann::json SceneSerializer::serializeLight2D(const Light2DComponent& light)
	{
		return {
			{"type", static_cast<uint32_t>(light.type)},
			{"color", {light.color.r, light.color.g, light.color.b, light.color.a}},
			{"direction", {light.direction.x, light.direction.y}},
			{"radius", light.radius},
			{"coneAngle", light.coneAngle},
			{"conePenumbra", light.conePenumbra},
			{"coneTilt", light.coneTilt},
			{"castShadows", light.castShadows},
		};
	}

	void SceneSerializer::deserializeLight2D(const nlohmann::json& lj, Light2DComponent& light)
	{
		const uint32_t rawType = lj.value("type", static_cast<uint32_t>(Light2DType::Directional));
		light.type = static_cast<Light2DType>(std::min<uint32_t>(rawType, 2u));
		if (lj.contains("color") && lj["color"].is_array() && lj["color"].size() >= 4)
		{
			light.color =
				vec4(std::clamp(lj["color"][0].get<float>(), 0.0f, 1.0f),
					 std::clamp(lj["color"][1].get<float>(), 0.0f, 1.0f),
					 std::clamp(lj["color"][2].get<float>(), 0.0f, 1.0f), std::max(lj["color"][3].get<float>(), 0.0f));
		}
		if (lj.contains("direction") && lj["direction"].is_array() && lj["direction"].size() >= 2)
		{
			const vec2 fallback =
				(light.type == Light2DType::Cone) ? vec2(0.0f, -1.0f) : vec2(0.70710678f, 0.70710678f);
			light.direction = WeirdRenderer::normalizeLightDirection2D(
				vec2(lj["direction"][0].get<float>(), lj["direction"][1].get<float>()), fallback);
		}
		light.radius = std::max(lj.value("radius", 10.0f), 0.0f);
		light.coneAngle = std::clamp(lj.value("coneAngle", 45.0f), 0.5f, 180.0f);
		light.conePenumbra = std::clamp(lj.value("conePenumbra", 10.0f), 0.0f, light.coneAngle);
		light.coneTilt = std::clamp(lj.value("coneTilt", 10.0f), 0.0f, 45.0f);
		light.castShadows = lj.value("castShadows", true);
	}

	nlohmann::json SceneSerializer::serializeToJson(Scene& scene, const std::string& referencePath,
													const std::unordered_map<Entity, Entity>* entityIdOverrides)
	{
		using json = nlohmann::json;

		std::unordered_set<Entity> reservedOverrideIds;
		std::unordered_map<Entity, Entity> fallbackIdOverrides;
		uint32_t nextFallbackId = scene.m_registry.getEntityCount().id;
		if (entityIdOverrides)
		{
			reservedOverrideIds.reserve(entityIdOverrides->size());
			for (const auto& [rtEnt, mappedId] : *entityIdOverrides)
			{
				if (mappedId != INVALID_ENTITY)
				{
					reservedOverrideIds.insert(mappedId);
					if (mappedId.id >= nextFallbackId)
					{
						nextFallbackId = mappedId.id + 1;
					}
				}
			}
		}

		auto mapId = [&](Entity e) -> Entity
		{
			if (entityIdOverrides && e != INVALID_ENTITY)
			{
				if (auto it = entityIdOverrides->find(e); it != entityIdOverrides->end())
				{
					return it->second;
				}
				if (reservedOverrideIds.count(e) > 0)
				{
					auto fbIt = fallbackIdOverrides.find(e);
					if (fbIt == fallbackIdOverrides.end())
					{
						while (nextFallbackId == INVALID_ENTITY.id ||
							   reservedOverrideIds.count(Entity{nextFallbackId}) > 0)
						{
							++nextFallbackId;
						}
						Entity assigned{nextFallbackId++};
						reservedOverrideIds.insert(assigned);
						fbIt = fallbackIdOverrides.emplace(e, assigned).first;
						Logger::warning("[SceneSerializer] Unmapped runtime entity " + std::to_string(e.id) +
										" collided with entityIdOverrides; remapping to " +
										std::to_string(assigned.id));
					}
					return fbIt->second;
				}
			}
			return e;
		};

		json j;
		j["version"] = 2;

		// Save camera state
		{
			auto& camTransform = scene.m_registry.getComponent<Transform>(scene.m_mainCamera);
			j["camera"]["position"] = {camTransform.position.x, camTransform.position.y, camTransform.position.z};
			j["camera"]["rotation"] = {camTransform.rotation.x, camTransform.rotation.y, camTransform.rotation.z};
			j["camera"]["scale"] = {camTransform.scale.x, camTransform.scale.y, camTransform.scale.z};
		}

		// Save entities (skip the main camera entity and blacklisted entities)
		json entitiesJson = json::array();

		const auto& blacklist = scene.m_serializationBlacklist;
		auto isBlacklisted = [&](Entity e) { return e == scene.m_mainCamera || blacklist.count(e); };

		{
			auto transformArray = scene.m_registry.getComponentArray<Transform>();
			auto shapeArray = scene.m_registry.getComponentArray<Shape>();
			auto uiShapeArray = scene.m_registry.getComponentArray<UIShape>();
			auto bindingArray = scene.m_registry.getComponentArray<ShapeParamBindings>();
			auto dotArray = scene.m_registry.getComponentArray<Dot>();
			auto rigidBodyArray = scene.m_registry.getComponentArray<RigidBody2D>();
			auto textArray = scene.m_registry.getComponentArray<TextRenderer>();
			auto light2DArray = scene.m_registry.getComponentArray<Light2DComponent>();

			std::unordered_map<Entity, json> entityMap;

			auto collectEntity = [&](Entity e) -> json&
			{
				if (entityMap.find(e) == entityMap.end())
				{
					entityMap[e] = json::object();
					entityMap[e]["id"] = mapId(e);
				}
				return entityMap[e];
			};

			// Transform (skip camera and blacklisted)
			for (size_t i = 0; i < transformArray->getSize(); i++)
			{
				Entity e = transformArray->getEntityAtIdx(i);
				if (isBlacklisted(e))
					continue;
				auto& t = transformArray->getDataAtIdx(i);
				auto& ej = collectEntity(e);
				ej["transform"] = {{"position", {t.position.x, t.position.y, t.position.z}},
								   {"rotation", {t.rotation.x, t.rotation.y, t.rotation.z}},
								   {"scale", {t.scale.x, t.scale.y, t.scale.z}}};
			}

			// Shape (skip UIShape entities – serialised separately)
			for (size_t i = 0; i < shapeArray->getSize(); i++)
			{
				Entity e = shapeArray->getEntityAtIdx(i);
				if (isBlacklisted(e))
					continue;
				if (uiShapeArray->hasData(e))
					continue;
				auto& s = shapeArray->getDataAtIdx(i);
				auto& ej = collectEntity(e);
				json shapeJson = {{"combination", static_cast<int>(s.combination)},
								  {"parameters", json(s.parameters)},
								  {"hasCollisions", s.hasCollisions},
								  {"layer", s.layer},
								  {"order", s.order},
								  {"material", s.material},
								  {"smoothFactor", s.smoothFactor}};
				if (const auto* customData = scene.m_services.shapes().getCustomShapeData(s.distanceFieldId))
				{
					shapeJson["assetPath"] =
						scene.m_services.resources().makePortableAssetPath(customData->filePath, referencePath);
				}
				else if (const char* builtinName = BuiltinShapes::toName(s.distanceFieldId))
				{
					shapeJson["type"] = builtinName;
				}
				ej["shape"] = std::move(shapeJson);
			}

			// ShapeParamBindings
			if (bindingArray)
			{
				for (size_t i = 0; i < bindingArray->getSize(); i++)
				{
					Entity e = bindingArray->getEntityAtIdx(i);
					if (isBlacklisted(e))
						continue;
					auto& b = bindingArray->getDataAtIdx(i);
					if (!b.hasAnyBinding())
						continue;

					json bindingsJson = json::array();
					for (size_t slot = 0; slot < ShapeParamBindings::MAX_SLOTS; ++slot)
					{
						const auto& s = b.slots[slot];
						if (s.source == ShapeParamBindingSource::None)
							continue;

						json sj = {
							{"param", slot},
							{"source", shapeParamBindingSourceToString(s.source)},
							{"offset", s.offset},
							{"scale", s.scale},
						};
						if (s.entityA != INVALID_ENTITY)
						{
							sj["entityA"] = mapId(s.entityA);
						}
						if (bindingUsesEntityB(s.source) && s.entityB != INVALID_ENTITY)
						{
							sj["entityB"] = mapId(s.entityB);
						}
						if (bindingUsesShapeParam(s.source))
						{
							sj["sourceParam"] = static_cast<int>(s.sourceParam);
						}
						if (s.source == ShapeParamBindingSource::LocalPosX ||
							s.source == ShapeParamBindingSource::LocalPosY || s.offsetY != 0.0f)
						{
							sj["offsetY"] = s.offsetY;
						}
						bindingsJson.push_back(std::move(sj));
					}
					if (!bindingsJson.empty())
					{
						auto& ej = collectEntity(e);
						ej["shapeParamBindings"] = std::move(bindingsJson);
					}
				}
			}

			// UIShape
			for (size_t i = 0; i < uiShapeArray->getSize(); i++)
			{
				Entity e = uiShapeArray->getEntityAtIdx(i);
				if (isBlacklisted(e))
					continue;
				auto& s = uiShapeArray->getDataAtIdx(i);
				auto& ej = collectEntity(e);
				json uiShapeJson = {{"combination", static_cast<int>(s.combination)},
									{"parameters", json(s.parameters)},
									{"layer", s.layer},
									{"order", s.order},
									{"material", s.material},
									{"smoothFactor", s.smoothFactor}};
				if (const auto* customData = scene.m_services.shapes().getCustomShapeData(s.distanceFieldId))
				{
					uiShapeJson["assetPath"] =
						scene.m_services.resources().makePortableAssetPath(customData->filePath, referencePath);
				}
				else if (const char* builtinName = BuiltinShapes::toName(s.distanceFieldId))
				{
					uiShapeJson["type"] = builtinName;
				}
				ej["uiShape"] = std::move(uiShapeJson);
			}

			// Dot
			for (size_t i = 0; i < dotArray->getSize(); i++)
			{
				Entity e = dotArray->getEntityAtIdx(i);
				if (isBlacklisted(e))
					continue;
				auto& r = dotArray->getDataAtIdx(i);
				auto& ej = collectEntity(e);
				ej["dot"] = {{"isStatic", r.isStatic}, {"materialId", r.materialId}};
			}

			// RigidBody2D – also save the simulation particle position
			for (size_t i = 0; i < rigidBodyArray->getSize(); i++)
			{
				Entity e = rigidBodyArray->getEntityAtIdx(i);
				if (isBlacklisted(e))
					continue;
				auto& rb = rigidBodyArray->getDataAtIdx(i);
				vec2 simPos = scene.m_simulation2D.getPosition(rb.simulationId);
				BodyType effectiveType = rb.isFixed ? BodyType::Fixed : rb.type;
				auto& ej = collectEntity(e);
				ej["rigidBody2D"] = {{"simulationId", rb.simulationId},
									 {"physicsPosition", {simPos.x, simPos.y}},
									 {"velocity", {rb.velocity.x, rb.velocity.y}},
									 {"mass", rb.mass},
									 {"bodyType", static_cast<int>(effectiveType)},
									 {"enableCollision", rb.enableCollision},
									 {"enableShapeCollision", rb.enableShapeCollision}};
			}

			// TextRenderer
			for (size_t i = 0; i < textArray->getSize(); i++)
			{
				Entity e = textArray->getEntityAtIdx(i);
				if (isBlacklisted(e))
					continue;
				auto& tr = textArray->getDataAtIdx(i);
				auto& ej = collectEntity(e);
				ej["textRenderer"] = {
					{"text", tr.text}, {"material", tr.material}, {"width", tr.width}, {"height", tr.height}};
			}

			// Light2DComponent
			if (light2DArray)
			{
				for (size_t i = 0; i < light2DArray->getSize(); i++)
				{
					Entity e = light2DArray->getEntityAtIdx(i);
					if (isBlacklisted(e))
						continue;
					auto& ej = collectEntity(e);
					ej["light2D"] = serializeLight2D(light2DArray->getDataAtIdx(i));
				}
			}

			// Save entities in deterministic serialized-ID order (SDF evaluation order is persisted explicitly via
			// Shape::layer and Shape::order).
			std::vector<std::pair<Entity, Entity>> orderedEntities;
			orderedEntities.reserve(entityMap.size());
			for (const auto& [runtimeEnt, _] : entityMap)
			{
				orderedEntities.emplace_back(mapId(runtimeEnt), runtimeEnt);
			}
			std::sort(orderedEntities.begin(), orderedEntities.end(), [](const auto& a, const auto& b)
					  { return (a.first.id != b.first.id) ? (a.first.id < b.first.id) : (a.second.id < b.second.id); });
			for (const auto& [serializedId, runtimeEnt] : orderedEntities)
			{
				entitiesJson.push_back(entityMap[runtimeEnt]);
			}
		}

		j["entities"] = entitiesJson;

		// Save entity names
		{
			json namesJson = json::array();
			for (const auto& [name, entity] : scene.m_nameToEntity)
			{
				if (isBlacklisted(entity))
					continue;
				namesJson.push_back({{"name", name}, {"entityId", mapId(entity)}});
			}
			j["names"] = namesJson;
		}

		// Save entity tags
		{
			json tagsJson = json::array();
			for (const auto& [entity, tags] : scene.m_entityToTags)
			{
				if (isBlacklisted(entity) || tags.empty())
					continue;
				tagsJson.push_back({{"entityId", mapId(entity)}, {"tags", tags}});
			}
			j["entityTags"] = tagsJson;
		}

		// Save clusters
		{
			json clustersJson = json::array();
			for (const auto& cluster : scene.m_clusters)
			{
				json cj;
				cj["id"] = cluster.id;
				cj["name"] = cluster.name;
				cj["type"] = cluster.type;
				cj["assetPath"] = scene.m_services.resources().makePortableAssetPath(cluster.assetPath, referencePath);
				cj["position"] = {cluster.position.x, cluster.position.y};
				cj["rotation"] = cluster.rotation;

				json entitiesJson = json::array();
				for (Entity e : cluster.entities)
				{
					if (!isBlacklisted(e))
						entitiesJson.push_back(mapId(e));
				}
				cj["entities"] = entitiesJson;

				json namesJson = json::object();
				for (const auto& [localName, e] : cluster.localNames)
				{
					if (!isBlacklisted(e))
						namesJson[localName] = mapId(e);
				}
				cj["names"] = namesJson;

				json tagsJson = json::array();
				for (const auto& t : cluster.tags)
					tagsJson.push_back(t);
				cj["tags"] = tagsJson;

				cj["hasOverrideMetadata"] = cluster.hasOverrideMetadata;

				if (!cluster.sourceEntityIds.empty())
				{
					json sourceIdsJson = json::object();
					for (const auto& [e, srcId] : cluster.sourceEntityIds)
					{
						if (!isBlacklisted(e) && srcId != INVALID_ENTITY)
						{
							sourceIdsJson[std::to_string(mapId(e).id)] = srcId.id;
						}
					}
					cj["sourceEntityIds"] = sourceIdsJson;
				}

				if (!cluster.entityOverrides.empty())
				{
					json overridesJson = json::object();
					for (const auto& [e, mask] : cluster.entityOverrides)
					{
						if (!isBlacklisted(e) && mask != ClusterOverrideFlag::None)
						{
							overridesJson[std::to_string(mapId(e).id)] = mask;
						}
					}
					cj["overrides"] = overridesJson;
				}

				clustersJson.push_back(cj);
			}
			j["clusters"] = clustersJson;
		}

		// Save physics constraints directly from ECS components
		{
			json distanceConstraintsJson = json::array();
			auto distConstraintArray = scene.m_registry.getComponentArray<DistanceConstraint>();
			if (distConstraintArray)
			{
				for (size_t i = 0; i < distConstraintArray->getSize(); i++)
				{
					Entity e = distConstraintArray->getEntityAtIdx(i);
					if (isBlacklisted(e))
						continue;
					auto& dc = distConstraintArray->getDataAtIdx(i);
					distanceConstraintsJson.push_back({{"entity", mapId(e)},
													   {"entityA", mapId(dc.entityA)},
													   {"entityB", mapId(dc.entityB)},
													   {"distance", dc.distance}});
				}
			}

			json springsJson = json::array();
			auto springArray = scene.m_registry.getComponentArray<Spring>();
			if (springArray)
			{
				for (size_t i = 0; i < springArray->getSize(); i++)
				{
					Entity e = springArray->getEntityAtIdx(i);
					if (isBlacklisted(e))
						continue;
					auto& sp = springArray->getDataAtIdx(i);
					springsJson.push_back({{"entity", mapId(e)},
										   {"entityA", mapId(sp.entityA)},
										   {"entityB", mapId(sp.entityB)},
										   {"distance", sp.restDistance},
										   {"k", sp.stiffness}});
				}
			}

			j["physics"] = {{"distanceConstraints", distanceConstraintsJson}, {"springs", springsJson}};
		}

		// Save 2D materials
		{
			json materialsJson = json::array();
			for (int i = 0; i < 16; ++i)
			{
				const auto& mat = scene.m_materials2D[i];
				json mj;
				mj["id"] = mat.id;
				mj["name"] = mat.name;
				mj["color"] = {mat.color.r, mat.color.g, mat.color.b, mat.color.a};
				mj["secondaryColor"] = {mat.secondaryColor.r, mat.secondaryColor.g, mat.secondaryColor.b,
										mat.secondaryColor.a};
				mj["pattern"] = static_cast<uint32_t>(mat.pattern);
				mj["patternScale"] = mat.patternScale;
				mj["emission"] = mat.emission;
				mj["subsurface"] = mat.subsurface;
				mj["roughness"] = mat.roughness;
				if (!mat.customPatternCode.empty())
				{
					mj["customPatternCode"] = mat.customPatternCode;
				}
				materialsJson.push_back(mj);
			}
			j["materials2D"] = materialsJson;
		}

		// Save background parameters
		{
			const auto& bg = scene.m_background;
			json bgJson;
			bgJson["type"] = static_cast<int>(bg.type);
			bgJson["primaryColor"] = {bg.primaryColor.r, bg.primaryColor.g, bg.primaryColor.b, bg.primaryColor.a};
			bgJson["secondaryColor"] = {bg.secondaryColor.r, bg.secondaryColor.g, bg.secondaryColor.b,
										bg.secondaryColor.a};
			bgJson["scale"] = bg.scale;
			bgJson["intensity"] = bg.intensity;
			bgJson["parallax"] = bg.parallax;
			if (!bg.customShaderCode.empty())
			{
				bgJson["customShaderCode"] = bg.customShaderCode;
			}
			j["background"] = std::move(bgJson);
		}

		// Save 2D lighting settings
		{
			const auto& l2d = scene.m_lighting2D;
			j["lighting2D"] = {
				{"ambientColor", {l2d.ambientColor.r, l2d.ambientColor.g, l2d.ambientColor.b}},
				{"ambientIntensity", l2d.ambientIntensity},
				{"enableShadows", l2d.enableShadows},
				{"enableFullShadows", l2d.enableFullShadows},
				{"autoShadowTint", l2d.autoShadowTint},
				{"shadowTint", {l2d.shadowTint.r, l2d.shadowTint.g, l2d.shadowTint.b}},
			};
		}

		return j;
	}

	void SceneSerializer::save(Scene& scene, const std::string& filename,
							   const std::unordered_map<Entity, Entity>* entityIdOverrides)
	{
		const nlohmann::json j = serializeToJson(scene, filename, entityIdOverrides);
		std::filesystem::path filePath(filename);
		if (filePath.has_parent_path())
		{
			std::filesystem::create_directories(filePath.parent_path());
		}

		std::ofstream outFile(filename);
		if (!outFile.is_open())
		{
			WeirdEngine::Logger::error("[SceneSerializer] Failed to open file for writing: " + filename);
			return;
		}
		outFile << dumpCompactJson(j, 2);
		WeirdEngine::Logger::log("[SceneSerializer] Scene saved to " + filename);
	}

	void SceneSerializer::load(Scene& scene, const std::string& path, SceneSerializer::NameMap* outNames,
							   bool restoreCamera, std::vector<Entity>* outEntities,
							   std::unordered_map<Entity, Entity>* outSourceEntityIds, bool refreshClustersFromAssets)
	{
		using json = nlohmann::json;

		std::ifstream inFile(path);
		if (!inFile.is_open())
		{
			if (!std::filesystem::exists(path))
				WeirdEngine::Logger::log("[SceneSerializer] No scene file at " + path + ", starting fresh");
			else
				WeirdEngine::Logger::error("[SceneSerializer] Failed to open file: " + path);
			return;
		}

		json j;
		try
		{
			inFile >> j;
		}
		catch (const json::parse_error& e)
		{
			WeirdEngine::Logger::error("[SceneSerializer] JSON parse error in " + path + ": " + e.what());
			return;
		}

		loadFromJson(scene, j, path, outNames, restoreCamera, outEntities, outSourceEntityIds,
					 refreshClustersFromAssets);
		WeirdEngine::Logger::log("[SceneSerializer] Scene loaded from " + path);
	}

	void SceneSerializer::loadFromJson(Scene& scene, const nlohmann::json& j, const std::string& referencePath,
									   SceneSerializer::NameMap* outNames, bool restoreCamera,
									   std::vector<Entity>* outEntities,
									   std::unordered_map<Entity, Entity>* outSourceEntityIds,
									   bool refreshClustersFromAssets)
	{
		using json = nlohmann::json;

		// Restore camera state
		if (restoreCamera && j.contains("camera"))
		{
			auto& camTransform = scene.m_registry.getComponent<Transform>(scene.m_mainCamera);
			const auto& cam = j["camera"];
			if (cam.contains("position"))
			{
				camTransform.position = vec3(cam["position"][0], cam["position"][1], cam["position"][2]);
				scene.m_registry.getComponentArray<Transform>()->setEntityDirty(scene.m_mainCamera, true);
			}
			if (cam.contains("rotation"))
				camTransform.rotation = vec3(cam["rotation"][0], cam["rotation"][1], cam["rotation"][2]);
			if (cam.contains("scale"))
				camTransform.scale = vec3(cam["scale"][0], cam["scale"][1], cam["scale"][2]);
		}

		// Map from saved simulationId → newly assigned simulationId
		std::unordered_map<SimulationID, SimulationID> simIdMap;
		// Map from saved entity id → newly created Entity
		std::unordered_map<Entity, Entity> entityIdMap;
		// Map from saved simulation id → newly created Entity
		std::unordered_map<SimulationID, Entity> simIdToEntityMap;

		struct LoadedShapeOrder
		{
			Entity entity = INVALID_ENTITY;
			uint16_t layer = 0;
			int32_t savedOrder = 0;
		};
		std::vector<LoadedShapeOrder> loadedShapes;

		// Restore entities
		if (j.contains("entities") && j["entities"].is_array())
		{
			for (const auto& ej : j["entities"])
			{
				Entity entity = scene.m_registry.createEntity();
				if (outEntities)
					outEntities->push_back(entity);
				if (entity == INVALID_ENTITY)
				{
					Logger::error("[SceneSerializer] Maximum entity capacity reached while loading scene; stopping "
								  "entity restoration.");
					break;
				}

				// Track saved-id → new-entity mapping for tag remapping
				if (ej.contains("id"))
				{
					Entity savedEntityId = ej["id"].get<Entity>();
					entityIdMap[savedEntityId] = entity;
					if (outSourceEntityIds)
					{
						(*outSourceEntityIds)[entity] = savedEntityId;
					}
				}

				if (ej.contains("transform"))
				{
					auto& t = scene.m_registry.addComponent<Transform>(entity);
					const auto& tj = ej["transform"];
					if (tj.contains("position"))
						t.position = vec3(tj["position"][0], tj["position"][1], tj["position"][2]);
					if (tj.contains("rotation"))
						t.rotation = vec3(tj["rotation"][0], tj["rotation"][1], tj["rotation"][2]);
					if (tj.contains("scale"))
						t.scale = vec3(tj["scale"][0], tj["scale"][1], tj["scale"][2]);
					scene.m_registry.getComponentArray<Transform>()->setEntityDirty(entity, true);
				}

				if (ej.contains("shape"))
				{
					const auto& sj = ej["shape"];
					const uint16_t layer = static_cast<uint16_t>(sj.value("layer", 0));
					const int32_t defaultOrder = ShapeService::computeNextOrder<Shape>(scene.m_registry, layer);
					auto& s = scene.m_registry.addComponent<Shape>(entity);
					s.combination = static_cast<CombinationType>(sj.value("combination", 0));
					s.hasCollisions = sj.value("hasCollisions", true);
					s.layer = layer;
					s.order = sj.contains("order") && sj["order"].is_number_integer() ? sj["order"].get<int32_t>()
																					  : defaultOrder;
					s.material = static_cast<uint16_t>(sj.value("material", 0));
					s.smoothFactor = sj.value("smoothFactor", 1.0f);
					if (sj.contains("assetPath") && sj["assetPath"].is_string())
					{
						std::string assetPath = sj["assetPath"].get<std::string>();
						if (!assetPath.empty())
						{
							std::string resolvedPath =
								scene.m_services.resources().resolveAssetPath(assetPath, referencePath);
							s.distanceFieldId = scene.m_services.shapes().loadCustomShape(resolvedPath);
						}
					}
					else if (sj.contains("type") && sj["type"].is_string())
					{
						ShapeId builtinId = 0;
						if (BuiltinShapes::fromName(sj["type"].get<std::string>(), builtinId))
						{
							s.distanceFieldId = builtinId;
						}
						else
						{
							Logger::error("[SceneSerializer] Unknown built-in shape type: " +
										  sj["type"].get<std::string>());
						}
					}
					if (sj.contains("parameters"))
					{
						for (int pi = 0; pi < (int)std::size(s.parameters) && pi < (int)sj["parameters"].size(); pi++)
							s.parameters[pi] =
								(sj["parameters"][pi].is_number() ? sj["parameters"][pi].get<float>() : 0.0f);
					}
					else if (const auto* customData = scene.m_services.shapes().getCustomShapeData(s.distanceFieldId))
					{
						std::copy(customData->defaultParameters.begin(), customData->defaultParameters.end(),
								  s.parameters);
					}
					scene.m_registry.getComponentArray<Shape>()->setEntityDirty(entity, true);
					scene.m_2DWorldRenderContext.shapesNeedUpdate = true;
					if (outEntities != nullptr)
					{
						loadedShapes.push_back({entity, s.layer, s.order});
					}
				}

				if (ej.contains("uiShape"))
				{
					const auto& sj = ej["uiShape"];
					const uint16_t layer = static_cast<uint16_t>(sj.value("layer", 0));
					const int32_t defaultOrder = ShapeService::computeNextOrder<UIShape>(scene.m_registry, layer);
					auto& s = scene.m_registry.addComponent<UIShape>(entity);
					s.combination = static_cast<CombinationType>(sj.value("combination", 0));
					s.layer = layer;
					s.order = sj.contains("order") && sj["order"].is_number_integer() ? sj["order"].get<int32_t>()
																					  : defaultOrder;
					s.material = static_cast<uint16_t>(sj.value("material", 0));
					s.smoothFactor = sj.value("smoothFactor", 10.0f);
					if (sj.contains("assetPath") && sj["assetPath"].is_string())
					{
						std::string assetPath = sj["assetPath"].get<std::string>();
						if (!assetPath.empty())
						{
							std::string resolvedPath =
								scene.m_services.resources().resolveAssetPath(assetPath, referencePath);
							s.distanceFieldId = scene.m_services.shapes().loadCustomShape(resolvedPath);
						}
					}
					else if (sj.contains("type") && sj["type"].is_string())
					{
						ShapeId builtinId = 0;
						if (BuiltinShapes::fromName(sj["type"].get<std::string>(), builtinId))
						{
							s.distanceFieldId = builtinId;
						}
						else
						{
							Logger::error("[SceneSerializer] Unknown built-in UI shape type: " +
										  sj["type"].get<std::string>());
						}
					}
					if (sj.contains("parameters"))
					{
						for (int pi = 0; pi < (int)std::size(s.parameters) && pi < (int)sj["parameters"].size(); pi++)
							s.parameters[pi] =
								(sj["parameters"][pi].is_number() ? sj["parameters"][pi].get<float>() : 0.0f);
					}
					else if (const auto* customData = scene.m_services.shapes().getCustomShapeData(s.distanceFieldId))
					{
						std::copy(customData->defaultParameters.begin(), customData->defaultParameters.end(),
								  s.parameters);
					}
					scene.m_UIRenderContext.shapesNeedUpdate = true;
				}

				if (ej.contains("dot"))
				{
					auto& r = scene.m_registry.addComponent<Dot>(entity);
					const auto& rj = ej["dot"];
					r.isStatic = rj.value("isStatic", false);
					r.materialId = static_cast<unsigned int>(rj.value("materialId", 0));
				}

				if (ej.contains("textRenderer"))
				{
					auto& tr = scene.m_registry.addComponent<TextRenderer>(entity);
					const auto& trj = ej["textRenderer"];
					tr.text = trj.value("text", std::string{});
					tr.material = static_cast<uint16_t>(trj.value("material", 0));
					tr.width = trj.value("width", 0.0f);
					tr.height = trj.value("height", 0.0f);
					scene.m_registry.getComponentArray<TextRenderer>()->setEntityDirty(entity, true);
				}

				if (ej.contains("light2D") && ej["light2D"].is_object())
				{
					auto& light = scene.m_registry.addComponent<Light2DComponent>(entity);
					deserializeLight2D(ej["light2D"], light);
					scene.m_registry.getComponentArray<Light2DComponent>()->setEntityDirty(entity, true);
				}

				if (ej.contains("rigidBody2D"))
				{
					auto& rb = scene.m_registry.addComponent<RigidBody2D>(entity);
					const auto& rbj = ej["rigidBody2D"];
					SimulationID savedSimId = rbj.value("simulationId", INVALID_SIMULATION_ID);

					if (rbj.contains("velocity"))
					{
						rb.velocity = vec2(rbj["velocity"][0].get<float>(), rbj["velocity"][1].get<float>());
					}
					rb.mass = rbj.value("mass", 1.0f);
					if (rbj.contains("bodyType"))
					{
						rb.type = static_cast<BodyType>(rbj["bodyType"].get<int>());
						rb.isFixed = (rb.type == BodyType::Fixed);
					}
					else if (rbj.contains("type"))
					{
						rb.type = static_cast<BodyType>(rbj["type"].get<int>());
						rb.isFixed = (rb.type == BodyType::Fixed);
					}
					else if (rbj.contains("isFixed"))
					{
						rb.isFixed = rbj.value("isFixed", false);
						rb.type = rb.isFixed ? BodyType::Fixed : BodyType::Dynamic;
					}

					if (rbj.contains("enableCollision"))
					{
						rb.enableCollision = rbj.value("enableCollision", true);
					}

					if (rbj.contains("enableShapeCollision"))
					{
						rb.enableShapeCollision = rbj.value("enableShapeCollision", true);
					}
					scene.m_registry.getComponentArray<RigidBody2D>()->setEntityDirty(
						entity, true); // Sync velocity, mass, fixed, and collision state to simulation

					if (rbj.contains("physicsPosition"))
					{
						vec2 savedPos(rbj["physicsPosition"][0].get<float>(), rbj["physicsPosition"][1].get<float>());
						scene.m_simulation2D.setPosition(rb.simulationId, savedPos);
					}

					if (savedSimId != INVALID_SIMULATION_ID)
					{
						simIdMap[savedSimId] = rb.simulationId;
						simIdToEntityMap[savedSimId] = entity;
					}
				}
			}
		}

		// Rebase Shape::order for sub-loads (clusters/prefabs) so newly spawned shapes sit above existing
		// shapes on each layer while preserving their internal relative CSG evaluation order.
		if (outEntities != nullptr && !loadedShapes.empty())
		{
			std::unordered_set<Entity> loadedShapeSet;
			loadedShapeSet.reserve(loadedShapes.size());
			std::vector<uint16_t> layers;
			layers.reserve(loadedShapes.size());
			for (const auto& entry : loadedShapes)
			{
				loadedShapeSet.insert(entry.entity);
				layers.push_back(entry.layer);
			}
			std::sort(layers.begin(), layers.end());
			layers.erase(std::unique(layers.begin(), layers.end()), layers.end());

			auto shapeArray = scene.m_registry.getComponentArray<Shape>();
			if (shapeArray)
			{
				for (uint16_t layer : layers)
				{
					int32_t maxExistingOrder = -1;
					for (size_t i = 0; i < shapeArray->getSize(); ++i)
					{
						Entity existingEnt = shapeArray->getEntityAtIdx(i);
						if (loadedShapeSet.count(existingEnt) > 0)
							continue;
						const auto& existingShape = shapeArray->getDataAtIdx(i);
						if (existingShape.layer == layer)
						{
							maxExistingOrder = (std::max)(maxExistingOrder, existingShape.order);
						}
					}

					std::vector<LoadedShapeOrder> layerEntries;
					for (const auto& entry : loadedShapes)
					{
						if (entry.layer == layer)
							layerEntries.push_back(entry);
					}
					std::stable_sort(layerEntries.begin(), layerEntries.end(),
									 [](const LoadedShapeOrder& a, const LoadedShapeOrder& b)
									 { return a.savedOrder < b.savedOrder; });

					for (size_t i = 0; i < layerEntries.size(); ++i)
					{
						auto& s = scene.m_registry.getComponent<Shape>(layerEntries[i].entity);
						const int32_t rebasedOrder = maxExistingOrder + 1 + static_cast<int32_t>(i);
						if (s.order != rebasedOrder)
						{
							s.order = rebasedOrder;
							shapeArray->setEntityDirty(layerEntries[i].entity, true);
						}
					}
				}
			}
		}

		auto tryReadUint32 = [](const json& val, uint32_t& out) -> bool
		{
			if (val.is_number_unsigned())
			{
				const uint64_t raw = val.get<uint64_t>();
				if (raw <= std::numeric_limits<uint32_t>::max())
				{
					out = static_cast<uint32_t>(raw);
					return true;
				}
				return false;
			}
			if (val.is_number_integer())
			{
				const int64_t raw = val.get<int64_t>();
				if (raw >= 0 && raw <= static_cast<int64_t>(std::numeric_limits<uint32_t>::max()))
				{
					out = static_cast<uint32_t>(raw);
					return true;
				}
			}
			return false;
		};

		auto tryReadEntityId = [&](const json& val, Entity& out) -> bool
		{
			uint32_t raw = 0;
			if (!tryReadUint32(val, raw))
			{
				return false;
			}
			out = Entity{raw};
			return true;
		};

		// Second pass: restore ShapeParamBindings now that all entities exist and entityIdMap is complete.
		if (j.contains("entities") && j["entities"].is_array())
		{
			for (const auto& ej : j["entities"])
			{
				if (!ej.contains("shapeParamBindings") || !ej["shapeParamBindings"].is_array() || !ej.contains("id"))
					continue;

				Entity savedOwnerId = INVALID_ENTITY;
				if (!tryReadEntityId(ej["id"], savedOwnerId))
					continue;
				auto ownerIt = entityIdMap.find(savedOwnerId);
				if (ownerIt == entityIdMap.end())
					continue;
				Entity owner = ownerIt->second;

				ShapeParamBindings comp{};
				for (const auto& bj : ej["shapeParamBindings"])
				{
					if (!bj.is_object() || !bj.contains("param") || !bj.contains("source"))
						continue;
					if (!bj["param"].is_number_integer() || !bj["source"].is_string())
						continue;

					const int paramIdx = bj["param"].get<int>();
					if (paramIdx < 0 || paramIdx >= static_cast<int>(ShapeParamBindings::MAX_SLOTS))
						continue;

					ShapeParamBindingSource source = ShapeParamBindingSource::None;
					if (!shapeParamBindingSourceFromString(bj["source"].get<std::string>(), source) ||
						source == ShapeParamBindingSource::None)
						continue;

					ShapeParamBinding binding{};
					binding.source = source;

					bool refBroken = false;
					if (bj.contains("entityA") && !bj["entityA"].is_null())
					{
						Entity savedA = INVALID_ENTITY;
						if (tryReadEntityId(bj["entityA"], savedA))
						{
							if (savedA != INVALID_ENTITY)
							{
								auto itA = entityIdMap.find(savedA);
								if (itA != entityIdMap.end())
								{
									binding.entityA = itA->second;
								}
								else
								{
									Logger::error("[SceneSerializer] Skipping ShapeParamBinding slot " +
												  std::to_string(paramIdx) + ": missing entityA ID " +
												  std::to_string(savedA.id));
									refBroken = true;
								}
							}
						}
						else
						{
							Logger::error("[SceneSerializer] Skipping ShapeParamBinding slot " +
										  std::to_string(paramIdx) + ": invalid entityA value.");
							refBroken = true;
						}
					}

					if (!refBroken && bindingUsesEntityB(source) && bj.contains("entityB") && !bj["entityB"].is_null())
					{
						Entity savedB = INVALID_ENTITY;
						if (tryReadEntityId(bj["entityB"], savedB))
						{
							if (savedB != INVALID_ENTITY)
							{
								auto itB = entityIdMap.find(savedB);
								if (itB != entityIdMap.end())
								{
									binding.entityB = itB->second;
								}
								else
								{
									Logger::error("[SceneSerializer] Skipping ShapeParamBinding slot " +
												  std::to_string(paramIdx) + ": missing entityB ID " +
												  std::to_string(savedB.id));
									refBroken = true;
								}
							}
						}
						else
						{
							Logger::error("[SceneSerializer] Skipping ShapeParamBinding slot " +
										  std::to_string(paramIdx) + ": invalid entityB value.");
							refBroken = true;
						}
					}

					if (refBroken)
						continue;

					if (bindingUsesShapeParam(source))
					{
						if (!bj.contains("sourceParam") || !bj["sourceParam"].is_number_integer())
							continue;
						const int srcParam = bj["sourceParam"].get<int>();
						if (srcParam < 0 || srcParam >= static_cast<int>(ShapeParamBindings::MAX_SLOTS))
							continue;
						binding.sourceParam = static_cast<uint8_t>(srcParam);
					}

					const float defaultScale =
						(source == ShapeParamBindingSource::MidPosX || source == ShapeParamBindingSource::MidPosY)
							? 0.5f
							: 1.0f;
					binding.offset = bj.value("offset", 0.0f);
					binding.offsetY = bj.value("offsetY", 0.0f);
					binding.scale = bj.value("scale", defaultScale);

					comp.slots[static_cast<size_t>(paramIdx)] = binding;
				}

				if (comp.hasAnyBinding())
				{
					auto& added = scene.m_registry.hasComponent<ShapeParamBindings>(owner)
									  ? scene.m_registry.getComponent<ShapeParamBindings>(owner)
									  : scene.m_registry.addComponent<ShapeParamBindings>(owner);
					added = comp;
					scene.m_registry.getComponentArray<ShapeParamBindings>()->setEntityDirty(owner, true);
				}
			}
		}

		// Restore physics constraints using the entity mapping (with legacy fallback)
		if (j.contains("physics"))
		{
			const auto& phys = j["physics"];

			if (phys.contains("distanceConstraints"))
			{
				for (const auto& dcj : phys["distanceConstraints"])
				{
					Entity entityA = INVALID_ENTITY, entityB = INVALID_ENTITY;

					if (dcj.contains("A"))
					{ // Legacy format
						SimulationID savedA = dcj.value("A", INVALID_SIMULATION_ID);
						SimulationID savedB = dcj.value("B", INVALID_SIMULATION_ID);
						if (simIdMap.find(savedA) != simIdMap.end() && simIdMap.find(savedB) != simIdMap.end())
						{
							entityA = simIdToEntityMap[savedA];
							entityB = simIdToEntityMap[savedB];
						}
					}
					else if (dcj.contains("entityA"))
					{ // Modern format
						Entity savedA = dcj.value("entityA", INVALID_ENTITY);
						Entity savedB = dcj.value("entityB", INVALID_ENTITY);
						if (entityIdMap.find(savedA) != entityIdMap.end() &&
							entityIdMap.find(savedB) != entityIdMap.end())
						{
							entityA = entityIdMap[savedA];
							entityB = entityIdMap[savedB];
						}
					}

					float dist = dcj.value("distance", 1.0f);
					float k = dcj.value("k", 1.0f);

					if (entityA != INVALID_ENTITY && entityB != INVALID_ENTITY)
					{
						if (k >= 1.0f)
						{
							Entity constraintEnt = scene.m_registry.createEntity();
							if (constraintEnt == INVALID_ENTITY)
							{
								Logger::error("[SceneSerializer] Maximum entity capacity reached while restoring "
											  "distance constraints.");
								break;
							}
							if (dcj.contains("entity"))
							{
								Entity savedConstraintId = dcj.value("entity", INVALID_ENTITY);
								if (savedConstraintId != INVALID_ENTITY)
								{
									entityIdMap[savedConstraintId] = constraintEnt;
									if (outSourceEntityIds)
									{
										(*outSourceEntityIds)[constraintEnt] = savedConstraintId;
									}
								}
							}
							if (outEntities)
								outEntities->push_back(constraintEnt);
							auto& constraint =
								scene.m_registry.addComponent<WeirdEngine::DistanceConstraint>(constraintEnt);
							constraint.entityA = entityA;
							constraint.entityB = entityB;
							constraint.distance = dist;
						}
						else
						{
							Entity springEnt = scene.m_registry.createEntity();
							if (springEnt == INVALID_ENTITY)
							{
								Logger::error("[SceneSerializer] Maximum entity capacity reached while restoring "
											  "legacy springs.");
								break;
							}
							if (dcj.contains("entity"))
							{
								Entity savedSpringId = dcj.value("entity", INVALID_ENTITY);
								if (savedSpringId != INVALID_ENTITY)
								{
									entityIdMap[savedSpringId] = springEnt;
									if (outSourceEntityIds)
									{
										(*outSourceEntityIds)[springEnt] = savedSpringId;
									}
								}
							}
							if (outEntities)
								outEntities->push_back(springEnt);
							auto& spring = scene.m_registry.addComponent<WeirdEngine::Spring>(springEnt);
							spring.entityA = entityA;
							spring.entityB = entityB;
							spring.stiffness = k;
							spring.restDistance = dist;
						}
					}
				}
			}

			if (phys.contains("springs"))
			{
				for (const auto& spj : phys["springs"])
				{
					Entity savedA = spj.value("entityA", INVALID_ENTITY);
					Entity savedB = spj.value("entityB", INVALID_ENTITY);

					if (entityIdMap.find(savedA) != entityIdMap.end() && entityIdMap.find(savedB) != entityIdMap.end())
					{
						Entity springEnt = scene.m_registry.createEntity();
						if (springEnt == INVALID_ENTITY)
						{
							Logger::error("[SceneSerializer] Maximum entity capacity reached while restoring springs.");
							break;
						}
						if (spj.contains("entity"))
						{
							Entity savedSpringId = spj.value("entity", INVALID_ENTITY);
							if (savedSpringId != INVALID_ENTITY)
							{
								entityIdMap[savedSpringId] = springEnt;
								if (outSourceEntityIds)
								{
									(*outSourceEntityIds)[springEnt] = savedSpringId;
								}
							}
						}
						if (outEntities)
							outEntities->push_back(springEnt);
						auto& spring = scene.m_registry.addComponent<WeirdEngine::Spring>(springEnt);
						spring.entityA = entityIdMap[savedA];
						spring.entityB = entityIdMap[savedB];
						spring.stiffness = spj.value("k", 1.0f);
						spring.restDistance = spj.value("distance", 1.0f);
					}
				}
			}

			if (phys.contains("gravitationalConstraints"))
			{
				for (const auto& gcj : phys["gravitationalConstraints"])
				{
					SimulationID savedA = gcj.value("A", INVALID_SIMULATION_ID);
					SimulationID savedB = gcj.value("B", INVALID_SIMULATION_ID);
					float g = gcj.value("g", 1.0f);

					auto itA = simIdMap.find(savedA);
					auto itB = simIdMap.find(savedB);
					if (itA != simIdMap.end() && itB != simIdMap.end())
					{
						scene.m_simulation2D.addGravitationalConstraint(itA->second, itB->second, g);
					}
				}
			}

			if (phys.contains("fixedObjects"))
			{
				for (const auto& fixedJ : phys["fixedObjects"])
				{
					SimulationID savedId = fixedJ.get<SimulationID>();
					auto it = simIdMap.find(savedId);
					if (it != simIdMap.end())
					{
						Entity e = simIdToEntityMap[savedId];
						if (scene.m_registry.hasComponent<RigidBody2D>(e))
						{
							auto& rb = scene.m_registry.getComponent<RigidBody2D>(e);
							rb.isFixed = true;
							rb.type = BodyType::Fixed;
							scene.m_registry.getComponentArray<RigidBody2D>()->setEntityDirty(e, true);
						}
						// The actual fix will happen in PhysicsSystem2D::update thanks to isDirty=true
					}
				}
			}
		}

		// Restore entity names after physics constraints so constraint entities are in entityIdMap
		// (with backwards-compatible "tags" fallback)
		const char* namesKey = j.contains("names") ? "names" : (j.contains("tags") ? "tags" : nullptr);
		if (namesKey && j[namesKey].is_array())
		{
			for (const auto& nameJ : j[namesKey])
			{
				if (!nameJ.contains("name") || !nameJ.contains("entityId"))
					continue;
				std::string name = nameJ["name"].get<std::string>();
				Entity savedId = nameJ["entityId"].get<Entity>();
				if (name.empty())
					continue;
				auto it = entityIdMap.find(savedId);
				if (it != entityIdMap.end())
				{
					Entity newEntity = it->second;
					if (outNames)
					{
						// Store in the caller-provided map instead of the scene
						(*outNames)[name] = newEntity;
					}
					else
					{
						// Use service provider to keep both maps in sync
						scene.m_services.names().setName(newEntity, name);
					}
				}
			}
		}

		// Restore entity tags after physics constraints so constraint entities are in entityIdMap
		if (j.contains("entityTags") && j["entityTags"].is_array())
		{
			for (const auto& item : j["entityTags"])
			{
				if (!item.contains("entityId") || !item.contains("tags"))
					continue;
				Entity savedId = item["entityId"].get<Entity>();
				auto it = entityIdMap.find(savedId);
				if (it != entityIdMap.end())
				{
					Entity newEntity = it->second;
					for (const auto& tagJ : item["tags"])
					{
						scene.m_services.tags().addTag(newEntity, tagJ.get<std::string>());
					}
				}
			}
		}

		// Restore clusters (only when loading the root scene, not when loading a sub-cluster asset)
		std::vector<uint32_t> loadedClusterIds;
		if (!outNames && j.contains("clusters") && j["clusters"].is_array())
		{
			std::unordered_set<uint32_t> usedClusterIds;
			uint32_t maxClusterId = 0;
			for (const auto& c : scene.m_clusters)
			{
				usedClusterIds.insert(c.id);
				if (c.id > maxClusterId)
					maxClusterId = c.id;
			}

			for (const auto& cj : j["clusters"])
			{
				ClusterInstance cluster;
				cluster.id = cj.value("id", 0u);
				if (cluster.id == 0 || usedClusterIds.count(cluster.id) > 0)
				{
					cluster.id = ++maxClusterId;
				}
				usedClusterIds.insert(cluster.id);
				if (cluster.id > maxClusterId)
					maxClusterId = cluster.id;
				cluster.name = cj.value("name", "");
				cluster.type = cj.value("type", "");
				cluster.assetPath = cj.value("assetPath", "");
				if (cj.contains("position") && cj["position"].is_array() && cj["position"].size() >= 2)
				{
					cluster.position = vec2(cj["position"][0].get<float>(), cj["position"][1].get<float>());
				}
				cluster.rotation = cj.value("rotation", 0.0f);

				if (cj.contains("entities") && cj["entities"].is_array())
				{
					for (const auto& ej : cj["entities"])
					{
						Entity oldId = ej.get<Entity>();
						auto it = entityIdMap.find(oldId);
						if (it != entityIdMap.end())
							cluster.entities.push_back(it->second);
					}
				}

				if (cj.contains("names") && cj["names"].is_object())
				{
					for (auto it = cj["names"].begin(); it != cj["names"].end(); ++it)
					{
						Entity oldId = it.value().get<Entity>();
						auto mapIt = entityIdMap.find(oldId);
						if (mapIt != entityIdMap.end())
							cluster.localNames[it.key()] = mapIt->second;
					}
				}

				if (cj.contains("tags") && cj["tags"].is_array())
				{
					for (const auto& tj : cj["tags"])
						cluster.tags.push_back(tj.get<std::string>());
				}

				cluster.hasOverrideMetadata = cj.value("hasOverrideMetadata", false);

				if (cj.contains("sourceEntityIds") && cj["sourceEntityIds"].is_object())
				{
					for (auto it = cj["sourceEntityIds"].begin(); it != cj["sourceEntityIds"].end(); ++it)
					{
						Entity srcEntId = INVALID_ENTITY;
						if (!tryReadEntityId(it.value(), srcEntId))
							continue;
						try
						{
							Entity savedEnt{static_cast<uint32_t>(std::stoul(it.key()))};
							auto mapIt = entityIdMap.find(savedEnt);
							if (mapIt != entityIdMap.end())
							{
								cluster.sourceEntityIds[mapIt->second] = srcEntId;
							}
						}
						catch (...)
						{
						}
					}
				}

				if (cj.contains("overrides") && cj["overrides"].is_object())
				{
					for (auto it = cj["overrides"].begin(); it != cj["overrides"].end(); ++it)
					{
						uint32_t mask = ClusterOverrideFlag::None;
						if (!tryReadUint32(it.value(), mask))
							continue;
						try
						{
							Entity savedEnt{static_cast<uint32_t>(std::stoul(it.key()))};
							auto mapIt = entityIdMap.find(savedEnt);
							if (mapIt != entityIdMap.end())
							{
								if (mask != ClusterOverrideFlag::None)
								{
									cluster.entityOverrides[mapIt->second] = mask;
								}
							}
						}
						catch (...)
						{
						}
					}
				}

				loadedClusterIds.push_back(cluster.id);
				scene.m_clusters.push_back(std::move(cluster));
			}

			scene.m_services.clusters().syncNextClusterId();

			// Ensure any spring or constraint whose endpoints belong to the same cluster is in that cluster's entities
			// list
			auto springArray = scene.m_registry.getComponentArray<Spring>();
			if (springArray)
			{
				for (size_t i = 0; i < springArray->getSize(); ++i)
				{
					Entity spEnt = springArray->getEntityAtIdx(i);
					auto& sp = springArray->getDataAtIdx(i);
					auto* clusterA = scene.m_services.clusters().getClusterForEntity(sp.entityA);
					auto* clusterB = scene.m_services.clusters().getClusterForEntity(sp.entityB);
					if (clusterA && clusterA == clusterB)
					{
						if (std::find(clusterA->entities.begin(), clusterA->entities.end(), spEnt) ==
							clusterA->entities.end())
						{
							clusterA->entities.push_back(spEnt);
						}
					}
				}
			}

			auto dcArray = scene.m_registry.getComponentArray<DistanceConstraint>();
			if (dcArray)
			{
				for (size_t i = 0; i < dcArray->getSize(); ++i)
				{
					Entity dcEnt = dcArray->getEntityAtIdx(i);
					auto& dc = dcArray->getDataAtIdx(i);
					auto* clusterA = scene.m_services.clusters().getClusterForEntity(dc.entityA);
					auto* clusterB = scene.m_services.clusters().getClusterForEntity(dc.entityB);
					if (clusterA && clusterA == clusterB)
					{
						if (std::find(clusterA->entities.begin(), clusterA->entities.end(), dcEnt) ==
							clusterA->entities.end())
						{
							clusterA->entities.push_back(dcEnt);
						}
					}
				}
			}
		}

		// Restore 2D materials (only when loading a full scene, not an asset cluster)
		if (outEntities == nullptr && j.contains("materials2D") && j["materials2D"].is_array())
		{
			for (const auto& mj : j["materials2D"])
			{
				uint16_t id = static_cast<uint16_t>(mj.value("id", 0));
				if (id < 16)
				{
					auto& mat = scene.m_materials2D[id];
					scene.m_material2DCount =
						std::max<uint16_t>(scene.m_material2DCount, static_cast<uint16_t>(id + 1));
					mat.id = id;
					mat.name = mj.value("name", "");
					if (mj.contains("color") && mj["color"].is_array() && mj["color"].size() >= 4)
					{
						mat.color = vec4(mj["color"][0], mj["color"][1], mj["color"][2], mj["color"][3]);
					}
					if (mj.contains("secondaryColor") && mj["secondaryColor"].is_array() &&
						mj["secondaryColor"].size() >= 4)
					{
						mat.secondaryColor = vec4(mj["secondaryColor"][0], mj["secondaryColor"][1],
												  mj["secondaryColor"][2], mj["secondaryColor"][3]);
					}
					mat.pattern = static_cast<Pattern2D>(mj.value("pattern", 0));
					mat.patternScale = mj.value("patternScale", 1.0f);
					mat.emission = mj.value("emission", 0.0f);
					mat.subsurface = mj.value("subsurface", 1.0f);
					mat.roughness = mj.value("roughness", 0.12f);
					mat.customPatternCode = mj.value("customPatternCode", "");
					if (!mat.name.empty())
					{
						scene.m_material2DNameToId[mat.name] = id;
					}
				}
			}
		}

		// Restore background parameters (only when loading a root scene, not a sub-file or asset cluster)
		if (!outNames && outEntities == nullptr && j.contains("background") && j["background"].is_object())
		{
			const auto& bgj = j["background"];
			auto& bg = scene.m_background;

			const int rawType = bgj.value("type", static_cast<int>(BackgroundType::Grid));
			const int clampedType = std::clamp(rawType, 0, static_cast<int>(BackgroundType::Custom));
			bg.type = static_cast<BackgroundType>(clampedType);

			if (bgj.contains("primaryColor") && bgj["primaryColor"].is_array() && bgj["primaryColor"].size() >= 4)
			{
				bg.primaryColor = vec4(bgj["primaryColor"][0].get<float>(), bgj["primaryColor"][1].get<float>(),
									   bgj["primaryColor"][2].get<float>(), bgj["primaryColor"][3].get<float>());
			}
			if (bgj.contains("secondaryColor") && bgj["secondaryColor"].is_array() && bgj["secondaryColor"].size() >= 4)
			{
				bg.secondaryColor = vec4(bgj["secondaryColor"][0].get<float>(), bgj["secondaryColor"][1].get<float>(),
										 bgj["secondaryColor"][2].get<float>(), bgj["secondaryColor"][3].get<float>());
			}
			bg.scale = bgj.value("scale", bg.scale);
			bg.intensity = bgj.value("intensity", bg.intensity);
			bg.parallax = bgj.value("parallax", bg.parallax);
			bg.customShaderCode = bgj.value("customShaderCode", std::string{});
		}

		// Restore 2D lighting settings (only when loading a root scene, not a sub-file or asset cluster)
		if (!outNames && outEntities == nullptr && j.contains("lighting2D") && j["lighting2D"].is_object())
		{
			const auto& lj = j["lighting2D"];
			auto& l2d = scene.m_lighting2D;
			if (lj.contains("ambientColor") && lj["ambientColor"].is_array() && lj["ambientColor"].size() >= 3)
			{
				l2d.ambientColor = vec3(std::clamp(lj["ambientColor"][0].get<float>(), 0.0f, 1.0f),
										std::clamp(lj["ambientColor"][1].get<float>(), 0.0f, 1.0f),
										std::clamp(lj["ambientColor"][2].get<float>(), 0.0f, 1.0f));
			}
			l2d.ambientIntensity = std::max(lj.value("ambientIntensity", l2d.ambientIntensity), 0.0f);
			l2d.enableShadows = lj.value("enableShadows", l2d.enableShadows);
			l2d.enableFullShadows = lj.value("enableFullShadows", l2d.enableFullShadows);
			l2d.autoShadowTint = lj.value("autoShadowTint", l2d.autoShadowTint);
			if (lj.contains("shadowTint") && lj["shadowTint"].is_array() && lj["shadowTint"].size() >= 3)
			{
				l2d.shadowTint = vec3(std::clamp(lj["shadowTint"][0].get<float>(), 0.0f, 1.0f),
									  std::clamp(lj["shadowTint"][1].get<float>(), 0.0f, 1.0f),
									  std::clamp(lj["shadowTint"][2].get<float>(), 0.0f, 1.0f));
			}
		}

		// Automatically refresh loaded cluster instances from their referenced .weirdcluster assets on disk
		// (only for root scene loads). Missing assets keep the baked scene entities as a safe fallback.
		if (refreshClustersFromAssets && !outNames && outEntities == nullptr && !loadedClusterIds.empty())
		{
			for (uint32_t clusterId : loadedClusterIds)
			{
				ClusterInstance* cluster = scene.m_services.clusters().getById(clusterId);
				if (!cluster || cluster->assetPath.empty())
				{
					continue;
				}

				const std::string originalAssetPath = cluster->assetPath;
				const std::string resolvedPath =
					scene.m_services.resources().resolveAssetPath(originalAssetPath, referencePath);
				std::error_code ec;
				if (resolvedPath.empty() || !std::filesystem::is_regular_file(resolvedPath, ec) || ec)
				{
					WeirdEngine::Logger::warning("[SceneSerializer] Cluster '" + cluster->name +
												 "' asset not found at '" + originalAssetPath +
												 "'; keeping baked scene entities.");
					continue;
				}

				std::vector<Entity> oldClusterEntities;
				if (outSourceEntityIds != nullptr)
				{
					oldClusterEntities = cluster->entities;
				}

				std::unordered_map<Entity, Entity> oldToNew;
				if (scene.m_services.clusters().reloadInstance(clusterId, resolvedPath, &oldToNew))
				{
					if (ClusterInstance* reloaded = scene.m_services.clusters().getById(clusterId))
					{
						reloaded->assetPath = originalAssetPath;
					}

					if (outSourceEntityIds != nullptr)
					{
						std::unordered_map<Entity, Entity> oldSavedIds;
						for (Entity oldEnt : oldClusterEntities)
						{
							auto it = outSourceEntityIds->find(oldEnt);
							if (it != outSourceEntityIds->end())
							{
								oldSavedIds[oldEnt] = it->second;
								outSourceEntityIds->erase(it);
							}
						}
						// Also purge any external constraints destroyed during reload before later clusters can
						// recycle their entity IDs.
						for (auto it = outSourceEntityIds->begin(); it != outSourceEntityIds->end();)
						{
							if (!scene.m_registry.isEntityAlive(it->first))
							{
								it = outSourceEntityIds->erase(it);
							}
							else
							{
								++it;
							}
						}
						for (const auto& [oldEnt, newEnt] : oldToNew)
						{
							auto it = oldSavedIds.find(oldEnt);
							if (it != oldSavedIds.end())
							{
								(*outSourceEntityIds)[newEnt] = it->second;
							}
						}
					}
				}
			}
		}

		// Ensure standalone and non-refreshed ShapeParamBindings are immediately evaluated on root scene loads.
		if (!outNames && outEntities == nullptr)
		{
			ShapeBindingSystem::update(scene.m_registry);
		}
	}

} // namespace WeirdEngine
