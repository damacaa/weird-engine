#include "TestHarness.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-engine/services/ShapeService.h"
#include "weird-engine/systems/RenderSystem.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-physics/components/Spring.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/components/SDFRenderer.h"
#include "weird-renderer/core/Display.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace WeirdEngine;
using WeirdTests::FloorPlaneSdf;
using WeirdTests::InspectableScene;
using WeirdTests::require;
using WeirdTests::SnapshotFile;

namespace
{
	void testResourceAndShapeAssetPathResolution()
	{
		ResourceManager resourceMgr;
		ResourceService resources(resourceMgr, ASSETS_PATH);

		const std::string sceneCtx = std::string(ASSETS_PATH) + "aquarium.weirdscene";
		const std::string resolvedRel = resources.resolveAssetPath("clam.weirdshape");
		const std::string resolvedSibling = resources.resolveAssetPath("clam.weirdshape", sceneCtx);
		const std::string resolvedWinLegacy = resources.resolveAssetPath(
			"D:\\Projects\\weird-engine\\examples\\sample-scenes\\assets\\player_head.weirdshape");
		const std::string resolvedWinLegacySubfolder = resources.resolveAssetPath(
			"D:\\Projects\\weird-engine\\examples\\sample-scenes\\assets\\tests\\fann.weirdshape");

		require(std::filesystem::exists(resolvedRel) && resolvedRel == resolvedSibling,
				"Relative shape asset paths must resolve cleanly against asset root and scene directory.");
		require(std::filesystem::exists(resolvedWinLegacy) &&
					std::filesystem::path(resolvedWinLegacy).filename() == "player_head.weirdshape",
				"Legacy cross-machine asset paths must resolve via assets/ suffix fallback.");
		require(std::filesystem::exists(resolvedWinLegacySubfolder) &&
					std::filesystem::path(resolvedWinLegacySubfolder).filename() == "fann.weirdshape",
				"Legacy cross-machine nested asset paths must resolve via assets/ suffix fallback.");
		require(resources.makePortableAssetPath(resolvedRel, sceneCtx) == "clam.weirdshape",
				"Portable asset path helper must strip local asset base directory.");

		Registry reg;
		PhysicsSettings settings{};
		Simulation2D sim(64, settings);
		std::vector<std::shared_ptr<IMathExpression>> sdfs{std::make_shared<FloorPlaneSdf>()};
		ShapeService shapes(reg, sim, sdfs, &resources);
		ShapeId clamId = shapes.loadCustomShape("clam.weirdshape");
		require(clamId != 0 && shapes.reloadCustomShape("clam.weirdshape"),
				"ShapeService must load and reload custom shapes from relative asset paths.");
		require(shapes.getCustomShapeData("clam.weirdshape") != nullptr,
				"ShapeService cache lookup must match relative and resolved paths consistently.");
	}

	void testPlatformerWorldClusterFixedBody(bool threaded)
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = threaded;
		manager.setPhysicsSettings(settings);

		const std::string name = std::string("test-platformer-") + (threaded ? "threaded" : "single");

		WeirdRenderer::Display::width = 800;
		WeirdRenderer::Display::height = 800;
		manager.setAssetsPath(ASSETS_PATH);
		manager.registerScene<InspectableScene<Scene>>(name, ASSETS_PATH "platformer_world.weirdscene");
		manager.loadScene(name);

		auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
		auto& registry = *scene.registry;
		auto& services = *scene.services;

		ClusterInstance* ameba = services.clusters().getByName("ameba_1");
		ClusterInstance* man = services.clusters().getByName("man_2");
		require(ameba != nullptr && man != nullptr,
				"platformer_world.weirdscene must load clusters ameba_1 and man_2.");

		const uint32_t amebaId = ameba->id;
		const uint32_t manId = man->id;

		auto countFixedInCluster = [&](const ClusterInstance& cluster, Entity& outSampleEntity, vec3& outSamplePos)
		{
			size_t count = 0;
			outSampleEntity = INVALID_ENTITY;
			for (Entity e : cluster.entities)
			{
				if (!registry.hasComponent<RigidBody2D>(e))
					continue;
				const auto& rb = registry.getComponent<RigidBody2D>(e);
				if (rb.type == BodyType::Fixed || rb.isFixed)
				{
					++count;
					outSampleEntity = e;
					outSamplePos = registry.getComponent<Transform>(e).position;
				}
			}
			return count;
		};

		Entity fixedAmebaEnt = INVALID_ENTITY;
		vec3 amebaFixedPosBefore(0.0f);
		require(countFixedInCluster(*ameba, fixedAmebaEnt, amebaFixedPosBefore) == 1,
				"ameba_1 in platformer_world.weirdscene must start with 1 Fixed anchor.");

		Entity fixedManSample = INVALID_ENTITY;
		vec3 manFixedSamplePos(0.0f);
		const size_t initialManFixedCount = countFixedInCluster(*man, fixedManSample, manFixedSamplePos);
		require(initialManFixedCount >= 1,
				"man_2 in platformer_world.weirdscene must start with at least 1 Fixed vertex.");
		const Entity manHeadBefore = man->getEntity("head");
		require(manHeadBefore != INVALID_ENTITY && registry.hasComponent<RigidBody2D>(manHeadBefore) &&
					registry.getComponent<RigidBody2D>(manHeadBefore).type == BodyType::Fixed,
				"man_2 local-named 'head' must start as BodyType::Fixed.");

		// Reload both clusters directly from their .weirdcluster assets (whose bodies are all Dynamic):
		// scene overrides must survive cluster reloads even when template entity ordering differs.
		require(services.clusters().reloadInstance(amebaId, ASSETS_PATH "organisms/ameba.weirdcluster"),
				"ameba_1 must reload from ameba.weirdcluster.");
		require(services.clusters().reloadInstance(manId, ASSETS_PATH "organisms/man.weirdcluster"),
				"man_2 must reload from man.weirdcluster.");

		ameba = services.clusters().getById(amebaId);
		man = services.clusters().getById(manId);
		require(ameba != nullptr && man != nullptr, "Reloaded clusters must remain registered.");

		Entity fixedAmebaAfter = INVALID_ENTITY;
		vec3 amebaFixedPosAfter(0.0f);
		require(countFixedInCluster(*ameba, fixedAmebaAfter, amebaFixedPosAfter) == 1,
				"ameba_1 must keep its Fixed anchor after reloading from ameba.weirdcluster.");
		require(glm::distance(vec2(amebaFixedPosAfter), vec2(amebaFixedPosBefore)) < 0.1f,
				"ameba_1 Fixed anchor must map back to the same corner vertex after scrambled reload.");
		require(ameba->hasOverrideMetadata &&
					(ameba->getOverrides(fixedAmebaAfter) & ClusterOverrideFlag::BodyType) != 0,
				"ameba_1 reload must promote inferred Fixed override into explicit override metadata.");

		Entity fixedManAfter = INVALID_ENTITY;
		require(countFixedInCluster(*man, fixedManAfter, manFixedSamplePos) == initialManFixedCount,
				"man_2 must keep all Fixed vertices after reloading from man.weirdcluster.");
		const Entity manHeadAfter = man->getEntity("head");
		require(manHeadAfter != INVALID_ENTITY && registry.hasComponent<RigidBody2D>(manHeadAfter) &&
					registry.getComponent<RigidBody2D>(manHeadAfter).type == BodyType::Fixed,
				"man_2 local-named 'head' must remain BodyType::Fixed after cluster reload.");

		// Second reload + snapshot roundtrip must preserve the Fixed anchor idempotently.
		require(services.clusters().reloadInstance(amebaId, ASSETS_PATH "organisms/ameba.weirdcluster"),
				"ameba_1 second reload must succeed.");
		ameba = services.clusters().getById(amebaId);
		require(countFixedInCluster(*ameba, fixedAmebaAfter, amebaFixedPosAfter) == 1,
				"ameba_1 must retain Fixed anchor across repeated reloads.");

		SnapshotFile saved;
		services.serialization().saveSnapshot(saved.path.string());
		require(std::filesystem::exists(saved.path), "platformer_world snapshot must save.");

		auto& mutRb = registry.getComponent<RigidBody2D>(fixedAmebaAfter);
		mutRb.type = BodyType::Dynamic;
		mutRb.isFixed = false;
		require(services.serialization().loadSnapshot(saved.path.string()),
				"platformer_world snapshot must restore cleanly.");

		const auto& restoredRb = registry.getComponent<RigidBody2D>(fixedAmebaAfter);
		const auto& restoredPos = registry.getComponent<Transform>(fixedAmebaAfter).position;
		require(restoredRb.type == BodyType::Fixed && restoredRb.isFixed,
				"ameba_1 anchor rigidbody must remain BodyType::Fixed after snapshot restore.");
		require(glm::length(restoredPos - amebaFixedPosAfter) < 1e-4f,
				"ameba_1 Fixed anchor position must remain unchanged.");
	}

	void testClusterReloadPreservesSceneOverrides(bool threaded)
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = threaded;
		manager.setPhysicsSettings(settings);

		const std::string namePrefix = std::string("test-cluster-ov-") + (threaded ? "threaded" : "single");

		struct TempAssetFile
		{
			std::filesystem::path path;
			explicit TempAssetFile(const std::string& ext)
			{
				static size_t seq = 0;
				const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
				path = std::filesystem::temp_directory_path() /
					   ("weird-cluster-override-" + std::to_string(tick) + "-" + std::to_string(seq++) + ext);
			}
			~TempAssetFile()
			{
				std::error_code ec;
				std::filesystem::remove(path, ec);
			}
		};

		TempAssetFile clusterFile(".weirdcluster");
		TempAssetFile sceneFile(".weirdscene");

		// v1 cluster asset: two dots ("anchor" at (0,0) and free dot at (2,0)), all Dynamic, material 1, mass 1.0
		{
			nlohmann::json cj = {
				{"version", 1},
				{"clusters", nlohmann::json::array()},
				{"entities",
				 {{{"id", 10},
				   {"dot", {{"isStatic", false}, {"materialId", 1}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {0.0f, 0.0f}},
					 {"simulationId", 0},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {0.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 20},
				   {"dot", {{"isStatic", false}, {"materialId", 1}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {2.0f, 0.0f}},
					 {"simulationId", 1},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {2.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}}}},
				{"names", {{{"name", "anchor"}, {"entityId", 10}}}},
				{"entityTags", nlohmann::json::array()},
				{"physics",
				 {{"distanceConstraints", nlohmann::json::array()},
				  {"springs", {{{"entity", 30}, {"entityA", 10}, {"entityB", 20}, {"distance", 2.0f}, {"k", 0.5f}}}}}},
				{"materials2D", nlohmann::json::array()}};
			std::ofstream out(clusterFile.path);
			out << cj.dump(2);
		}

		WeirdRenderer::Display::width = 800;
		WeirdRenderer::Display::height = 800;
		manager.setAssetsPath(ASSETS_PATH);
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-a");
		manager.loadScene(namePrefix + "-a");

		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			ClusterInstance& cluster = services.clusters().instantiate(clusterFile.path.string(), vec2(5.0f, 1.0f));
			const uint32_t clusterId = cluster.id;
			const Entity anchor = cluster.getEntity("anchor");
			require(anchor != INVALID_ENTITY, "Cluster must resolve local name 'anchor'.");

			// Add an external scene entity attached to 'anchor' via a Spring
			const Entity extAnchor = registry.createEntity();
			registry.addComponent<Transform>(extAnchor).position = vec3(5.0f, 4.0f, 0.0f);
			registry.addComponent<RigidBody2D>(extAnchor).type = BodyType::Fixed;
			const Entity extSpringEnt = registry.createEntity();
			auto& extSpring = registry.addComponent<Spring>(extSpringEnt);
			extSpring.entityA = extAnchor;
			extSpring.entityB = anchor;
			extSpring.restDistance = 2.5f;
			extSpring.stiffness = 0.75f;

			// Override multiple properties on 'anchor' in the scene
			auto& rb = registry.getComponent<RigidBody2D>(anchor);
			rb.type = BodyType::Fixed;
			rb.isFixed = true;
			rb.mass = 4.5f;
			rb.enableCollision = false;
			registry.getComponent<Dot>(anchor).materialId = 9;
			registry.getComponent<Transform>(anchor).position = vec3(5.0f, 2.5f, 0.0f);
			services.names().setName(anchor, "PinnedBridgeAnchor");
			services.tags().addTag(anchor, "bridge_pin");
			services.clusters().markEntityOverride(
				anchor, ClusterOverrideFlag::BodyType | ClusterOverrideFlag::Mass |
							ClusterOverrideFlag::EnableCollision | ClusterOverrideFlag::DotMaterial |
							ClusterOverrideFlag::Position | ClusterOverrideFlag::GlobalName |
							ClusterOverrideFlag::CustomTags);

			SceneSerializer::save(scene, sceneFile.path.string());

			// Verify reload inside the current scene updates un-overridden fields and keeps all overrides
			// First write v2 cluster asset: reversed entity order, dot 20 material->7 & mass->3.0, plus new dot 25
			{
				nlohmann::json cj2 = {
					{"version", 1},
					{"clusters", nlohmann::json::array()},
					{"entities",
					 {{{"id", 20},
					   {"dot", {{"isStatic", false}, {"materialId", 7}}},
					   {"rigidBody2D",
						{{"bodyType", 0},
						 {"enableCollision", true},
						 {"enableShapeCollision", true},
						 {"mass", 3.0f},
						 {"physicsPosition", {2.0f, 0.0f}},
						 {"simulationId", 0},
						 {"velocity", {0.0f, 0.0f}}}},
					   {"transform",
						{{"position", {2.0f, 0.0f, 0.0f}},
						 {"rotation", {0.0f, 0.0f, 0.0f}},
						 {"scale", {1.0f, 1.0f, 1.0f}}}}},
					  {{"id", 25},
					   {"dot", {{"isStatic", false}, {"materialId", 6}}},
					   {"rigidBody2D",
						{{"bodyType", 0},
						 {"enableCollision", true},
						 {"enableShapeCollision", true},
						 {"mass", 1.0f},
						 {"physicsPosition", {4.0f, 0.0f}},
						 {"simulationId", 1},
						 {"velocity", {0.0f, 0.0f}}}},
					   {"transform",
						{{"position", {4.0f, 0.0f, 0.0f}},
						 {"rotation", {0.0f, 0.0f, 0.0f}},
						 {"scale", {1.0f, 1.0f, 1.0f}}}}},
					  {{"id", 10},
					   {"dot", {{"isStatic", false}, {"materialId", 1}}},
					   {"rigidBody2D",
						{{"bodyType", 0},
						 {"enableCollision", true},
						 {"enableShapeCollision", true},
						 {"mass", 1.0f},
						 {"physicsPosition", {0.0f, 0.0f}},
						 {"simulationId", 2},
						 {"velocity", {0.0f, 0.0f}}}},
					   {"transform",
						{{"position", {0.0f, 0.0f, 0.0f}},
						 {"rotation", {0.0f, 0.0f, 0.0f}},
						 {"scale", {1.0f, 1.0f, 1.0f}}}}}}},
					{"names", {{{"name", "anchor"}, {"entityId", 10}}}},
					{"entityTags", nlohmann::json::array()},
					{"physics",
					 {{"distanceConstraints", nlohmann::json::array()},
					  {"springs",
					   {{{"entity", 30}, {"entityA", 10}, {"entityB", 20}, {"distance", 2.0f}, {"k", 0.5f}}}}}},
					{"materials2D", nlohmann::json::array()}};
				std::ofstream out(clusterFile.path);
				out << cj2.dump(2);
			}

			require(services.clusters().reloadInstance(clusterId, clusterFile.path.string()),
					"Cluster reload from v2 asset must succeed.");
			require(registry.isEntityAlive(extSpringEnt) && registry.hasComponent<Spring>(extSpringEnt),
					"External spring attached to cluster member must survive cluster reload.");
			const Entity newAnchor = cluster.getEntity("anchor");
			require(registry.getComponent<Spring>(extSpringEnt).entityB == newAnchor,
					"Surviving external spring must rebind to the reloaded cluster member.");
		}

		// Now load the previously saved .weirdscene (with persisted overrides & sourceEntityIds) into a fresh Scene,
		// then reload its cluster against v2 asset and verify everything survives save/load + reload.
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-b", sceneFile.path.string());
		manager.loadScene(namePrefix + "-b");
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			require(services.clusters().getAll().size() == 1, "Saved scene must restore cluster instance.");
			const uint32_t clusterId = services.clusters().getAll().front().id;
			require(services.clusters().reloadInstance(clusterId, clusterFile.path.string()),
					"Cluster reload after scene save/load must succeed.");

			ClusterInstance* cluster = services.clusters().getById(clusterId);
			require(cluster != nullptr, "Reloaded cluster must exist.");
			const Entity anchor = cluster->getEntity("anchor");
			require(anchor != INVALID_ENTITY, "Reloaded cluster must retain 'anchor' localName.");

			const auto& rbAnchor = registry.getComponent<RigidBody2D>(anchor);
			require(rbAnchor.type == BodyType::Fixed && rbAnchor.isFixed,
					"BodyType override on cluster member must survive save/load + reload.");
			require(std::abs(rbAnchor.mass - 4.5f) < 1e-4f, "Mass override must survive reload.");
			require(!rbAnchor.enableCollision && rbAnchor.enableShapeCollision,
					"Collision flag override must survive reload.");
			require(registry.getComponent<Dot>(anchor).materialId == 9, "Dot material override must survive reload.");
			require(std::abs(registry.getComponent<Transform>(anchor).position.y - 2.5f) < 1e-3f,
					"Relative position override must survive reload.");
			require(services.names().getEntityByName("PinnedBridgeAnchor") == anchor,
					"Global entity name override must survive reload.");
			require(services.tags().hasTag(anchor, "bridge_pin"), "Custom entity tag override must survive reload.");

			int dotMat7Count = 0;
			int dotMat6Count = 0;
			bool updatedUnoverriddenMass = false;
			for (Entity e : cluster->entities)
			{
				if (!registry.hasComponent<Dot>(e) || e == anchor)
					continue;
				const auto& d = registry.getComponent<Dot>(e);
				if (d.materialId == 7)
				{
					++dotMat7Count;
					if (std::abs(registry.getComponent<RigidBody2D>(e).mass - 3.0f) < 1e-4f)
						updatedUnoverriddenMass = true;
				}
				else if (d.materialId == 6)
				{
					++dotMat6Count;
				}
			}
			require(dotMat7Count == 1 && updatedUnoverriddenMass,
					"Un-overridden cluster member must pull updated material & mass from reloaded asset.");
			require(dotMat6Count == 1, "Newly added entity in reloaded cluster asset must appear in scene.");
		}
	}

	void testSceneSerializerInMemoryRoundTrip(bool threaded)
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = threaded;
		manager.setPhysicsSettings(settings);

		const std::string namePrefix = std::string("test-serializer-json-") + (threaded ? "threaded" : "single");

		WeirdRenderer::Display::width = 800;
		WeirdRenderer::Display::height = 800;
		manager.setAssetsPath(ASSETS_PATH);
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-src");
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-dst");
		manager.loadScene(namePrefix + "-src");

		nlohmann::json savedJson;
		Entity srcBox = INVALID_ENTITY;
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			srcBox = registry.createEntity();
			auto& shape = registry.addComponent<Shape>(srcBox);
			shape.distanceFieldId = static_cast<ShapeId>(DefaultShapes::Box);
			shape.parameters[0] = 3.5f;
			shape.parameters[1] = -2.0f;
			shape.parameters[2] = 1.25f;
			shape.parameters[3] = 0.75f;
			shape.parameters[DefaultShapes::Box::OutlineThickness] = 0.15f;
			shape.material = 4;
			services.names().setName(srcBox, "UndoBox");
			services.tags().addTag(srcBox, "editable");

			savedJson = SceneSerializer::serializeToJson(scene);
			require(savedJson["entities"].size() == 1 &&
						!savedJson["entities"][0]["shape"].contains("distanceFieldId") &&
						savedJson["entities"][0]["shape"].value("type", "") == "Box",
					"Serialized built-in Shape JSON must store string 'type' without numeric 'distanceFieldId'.");
			savedJson.erase("camera");
		}

		manager.loadScene(namePrefix + "-dst");
		{
			auto& dstScene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *dstScene.registry;
			auto& services = *dstScene.services;

			const Entity camEnt = services.render().getCameraEntity();
			registry.getComponent<Transform>(camEnt).position = vec3(42.0f, -17.0f, 20.0f);

			std::unordered_map<Entity, Entity> newToSaved;
			SceneSerializer::loadFromJson(dstScene, savedJson, "", nullptr, false, nullptr, &newToSaved);

			const vec3 camPosAfter = registry.getComponent<Transform>(camEnt).position;
			require(std::abs(camPosAfter.x - 42.0f) < 1e-4f && std::abs(camPosAfter.y + 17.0f) < 1e-4f,
					"loadFromJson(restoreCamera=false) must preserve the editor camera position.");

			const Entity restoredBox = services.names().getEntityByName("UndoBox");
			require(restoredBox != INVALID_ENTITY && registry.hasComponent<Shape>(restoredBox),
					"In-memory loadFromJson must restore entity and Shape component.");
			require(newToSaved.count(restoredBox) == 1 && newToSaved[restoredBox] == srcBox,
					"outSourceEntityIds must map restored entity back to serialized source id.");
			require(services.tags().hasTag(restoredBox, "editable"),
					"In-memory loadFromJson must restore entity tags.");
			const auto& restoredShape = registry.getComponent<Shape>(restoredBox);
			require(restoredShape.distanceFieldId == DefaultShapes::Box &&
						std::abs(restoredShape.parameters[0] - 3.5f) < 1e-4f &&
						std::abs(restoredShape.parameters[DefaultShapes::Box::OutlineThickness] - 0.15f) < 1e-4f &&
						restoredShape.material == 4,
					"In-memory loadFromJson must restore Shape type, parameters, OutlineThickness, and material.");
		}
	}
	void testShapeParamBindingsClusterLifecycle(bool threaded)
	{
		constexpr float kPi = 3.14159265358979323846f;
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = threaded;
		manager.setPhysicsSettings(settings);
		manager.setAssetsPath(ASSETS_PATH);

		const std::string suffix = threaded ? "threaded" : "single";
		const std::string authorSceneName = "test-binding-author-" + suffix;
		const std::string targetSceneName = "test-binding-target-" + suffix;
		manager.registerScene<InspectableScene<Scene>>(authorSceneName);
		manager.registerScene<InspectableScene<Scene>>(targetSceneName);

		const std::filesystem::path tempClusterPath =
			std::filesystem::temp_directory_path() / ("weird_test_shape_cluster_" + suffix + ".weirdcluster");
		struct TempFileGuard
		{
			std::filesystem::path path;
			~TempFileGuard()
			{
				std::error_code ec;
				std::filesystem::remove(path, ec);
			}
		} clusterFileGuard{tempClusterPath};

		// 1. Author a reusable cluster with 2 dots, 1 spring, 1 bound Line, 1 bound Box, 1 unbound Circle
		manager.loadScene(authorSceneName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			const Entity dotA = registry.createEntity();
			registry.addComponent<Transform>(dotA).position = vec3(-2.0f, 0.0f, 0.0f);
			registry.addComponent<Dot>(dotA).materialId = 1;
			registry.addComponent<RigidBody2D>(dotA).isFixed = true;
			services.names().setName(dotA, "dotA");

			const Entity dotB = registry.createEntity();
			registry.addComponent<Transform>(dotB).position = vec3(2.0f, 0.0f, 0.0f);
			registry.addComponent<Dot>(dotB).materialId = 2;
			registry.addComponent<RigidBody2D>(dotB).isFixed = true;
			services.names().setName(dotB, "dotB");

			const Entity spEnt = registry.createEntity();
			auto& sp = registry.addComponent<Spring>(spEnt);
			sp.entityA = dotA;
			sp.entityB = dotB;
			sp.restDistance = 4.0f;
			sp.stiffness = 0.5f;

			const Entity lineEnt = registry.createEntity();
			auto& line = registry.addComponent<Shape>(lineEnt);
			line.distanceFieldId = DefaultShapes::Line;
			line.hasCollisions = false;
			line.layer = 0;
			line.order = 0;
			auto& lineBind = registry.addComponent<ShapeParamBindings>(lineEnt);
			lineBind.slots[0] = {dotA, INVALID_ENTITY, ShapeParamBindingSource::PosX, 0, 0, 0.0f, 0.0f, 1.0f};
			lineBind.slots[1] = {dotA, INVALID_ENTITY, ShapeParamBindingSource::PosY, 0, 0, 0.0f, 0.0f, 1.0f};
			lineBind.slots[2] = {dotB, INVALID_ENTITY, ShapeParamBindingSource::PosX, 0, 0, 0.0f, 0.0f, 1.0f};
			lineBind.slots[3] = {dotB, INVALID_ENTITY, ShapeParamBindingSource::PosY, 0, 0, 0.0f, 0.0f, 1.0f};
			services.names().setName(lineEnt, "boneLine");

			const Entity boxEnt = registry.createEntity();
			auto& box = registry.addComponent<Shape>(boxEnt);
			box.distanceFieldId = DefaultShapes::Box;
			box.hasCollisions = false;
			box.layer = 0;
			box.order = 1;
			box.parameters[DefaultShapes::Box::SizeY] = 0.5f;
			auto& boxBind = registry.addComponent<ShapeParamBindings>(boxEnt);
			boxBind.slots[0] = {dotA, dotB, ShapeParamBindingSource::LocalPosX, 0, 0, 2.0f, 1.0f, 1.0f};
			boxBind.slots[1] = {dotA, dotB, ShapeParamBindingSource::LocalPosY, 0, 0, 2.0f, 1.0f, 1.0f};
			boxBind.slots[2] = {dotA, dotB, ShapeParamBindingSource::Distance, 0, 0, 0.0f, 0.0f, 0.5f};
			boxBind.slots[5] = {dotA, dotB, ShapeParamBindingSource::AngleFromRight, 0, 0, 0.0f, 0.0f, 1.0f};
			services.names().setName(boxEnt, "boneBox");

			const Entity circleEnt = registry.createEntity();
			auto& circle = registry.addComponent<Shape>(circleEnt);
			circle.distanceFieldId = DefaultShapes::Circle;
			circle.hasCollisions = false;
			circle.layer = 0;
			circle.order = 2;
			circle.parameters[0] = 0.0f;
			circle.parameters[1] = 1.0f;
			circle.parameters[2] = 0.5f;
			services.names().setName(circleEnt, "freeCircle");

			SceneSerializer::save(scene, tempClusterPath.string());
		}

		// 2. Load into a target scene with a pre-existing Layer 0 shape (order = 0)
		manager.loadScene(targetSceneName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			const Entity existing = registry.createEntity();
			auto& existingShape = registry.addComponent<Shape>(existing);
			existingShape.distanceFieldId = DefaultShapes::Circle;
			existingShape.layer = 0;
			existingShape.order = 0;

			// Instantiate cluster 1 at (10, 5), rotated +90 deg CCW
			ClusterInstance& c1 =
				services.clusters().instantiate(tempClusterPath.string(), vec2(10.0f, 5.0f), kPi * 0.5f, "rig_1");
			const uint32_t c1Id = c1.id;
			const Entity c1DotA = c1.getEntity("dotA");
			const Entity c1DotB = c1.getEntity("dotB");
			const Entity c1Line = c1.getEntity("boneLine");
			const Entity c1Box = c1.getEntity("boneBox");
			const Entity c1Circle = c1.getEntity("freeCircle");
			require(c1DotA != INVALID_ENTITY && c1DotB != INVALID_ENTITY && c1Line != INVALID_ENTITY &&
						c1Box != INVALID_ENTITY && c1Circle != INVALID_ENTITY,
					"All named cluster entities must exist after instantiate().");

			const auto& l1Bind = registry.getComponent<ShapeParamBindings>(c1Line);
			require(l1Bind.slots[0].entityA == c1DotA && l1Bind.slots[2].entityA == c1DotB,
					"Cluster instantiate must remap binding entity IDs to cluster 1's own dots.");

			const auto& l1Shape = registry.getComponent<Shape>(c1Line);
			require(std::abs(l1Shape.parameters[0] - 10.0f) < 1e-3f && std::abs(l1Shape.parameters[1] - 3.0f) < 1e-3f &&
						std::abs(l1Shape.parameters[2] - 10.0f) < 1e-3f &&
						std::abs(l1Shape.parameters[3] - 7.0f) < 1e-3f,
					"Bound Line must immediately sync to rotated/translated cluster dots at instantiate().");

			const auto& b1Shape = registry.getComponent<Shape>(c1Box);
			// Local (2, 1) from (10, 3) with right=(0,1), up=(-1,0) -> (9, 5), angle = -pi/2, half-width = 2.0
			require(std::abs(b1Shape.parameters[0] - 9.0f) < 1e-3f && std::abs(b1Shape.parameters[1] - 5.0f) < 1e-3f &&
						std::abs(b1Shape.parameters[2] - 2.0f) < 1e-3f &&
						std::abs(b1Shape.parameters[5] - (-kPi * 0.5f)) < 1e-3f,
					"Bound Box LocalPos/Distance/AngleFromRight must immediately sync after rotated instantiate().");

			const auto& cir1Shape = registry.getComponent<Shape>(c1Circle);
			// Unbound circle at (0, 1) rotated +90 deg CCW -> (-1, 0), translated by (10, 5) -> (9, 5)
			require(std::abs(cir1Shape.parameters[0] - 9.0f) < 1e-3f &&
						std::abs(cir1Shape.parameters[1] - 5.0f) < 1e-3f,
					"Unbound Circle inside cluster must rotate and translate on instantiate().");

			require(l1Shape.order == 1 && b1Shape.order == 2 && cir1Shape.order == 3,
					"Cluster 1 Shape::order must be rebased above existing Layer 0 shape while preserving relative "
					"order.");

			// Instantiate cluster 2 at (-8, 3), rot = 0
			ClusterInstance& c2 =
				services.clusters().instantiate(tempClusterPath.string(), vec2(-8.0f, 3.0f), 0.0f, "rig_2");
			const Entity c2Line = c2.getEntity("boneLine");
			const Entity c2Box = c2.getEntity("boneBox");
			const Entity c2Circle = c2.getEntity("freeCircle");
			require(registry.getComponent<Shape>(c2Line).order == 4 && registry.getComponent<Shape>(c2Box).order == 5 &&
						registry.getComponent<Shape>(c2Circle).order == 6,
					"Cluster 2 Shape::order must be rebased above Cluster 1 shapes.");
			require(registry.getComponent<ShapeParamBindings>(c2Line).slots[0].entityA == c2.getEntity("dotA") &&
						registry.getComponent<ShapeParamBindings>(c2Line).slots[0].entityA != c1DotA,
					"Cluster 2 bindings must reference Cluster 2's own dots, not Cluster 1's.");

			// Reload Cluster 1 and verify bindings remain valid & remapped
			require(services.clusters().reloadInstance(c1Id, tempClusterPath.string()),
					"reloadInstance() must succeed for shape+binding cluster.");
			ClusterInstance* c1Reloaded = services.clusters().getById(c1Id);
			require(c1Reloaded != nullptr, "Reloaded cluster must remain registered.");
			const Entity rDotA = c1Reloaded->getEntity("dotA");
			const Entity rLine = c1Reloaded->getEntity("boneLine");
			require(rDotA != INVALID_ENTITY && rLine != INVALID_ENTITY &&
						registry.getComponent<ShapeParamBindings>(rLine).slots[0].entityA == rDotA,
					"Reloaded cluster must remap ShapeParamBindings to newly loaded dot entities.");

			// JSON round-trip via SceneSerializer
			const nlohmann::json sceneJson = SceneSerializer::serializeToJson(scene);
			require(sceneJson.contains("entities"), "Serialized scene must contain entities array.");

			// Binary snapshot round-trip
			SnapshotFile snap;
			require(services.serialization().saveSnapshot(snap.path.string()),
					"Snapshot save must support ShapeParamBindings.");
			registry.getComponent<ShapeParamBindings>(rLine).slots[0].offset = 99.0f;
			require(services.serialization().loadSnapshot(snap.path.string()),
					"Snapshot load must restore ShapeParamBindings.");
			require(std::abs(registry.getComponent<ShapeParamBindings>(rLine).slots[0].offset) < 1e-5f,
					"Snapshot restore must revert mutated ShapeParamBindings offset.");
		}
	}

	void testSceneLoadAutoRefreshesClusters(bool threaded)
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = threaded;
		manager.setPhysicsSettings(settings);

		const std::string suffix = threaded ? "threaded" : "single";
		const std::string namePrefix = "test-cluster-autorefresh-" + suffix;

		struct TempAssetFile
		{
			std::filesystem::path path;
			explicit TempAssetFile(const std::string& ext)
			{
				static size_t seq = 0;
				const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
				path = std::filesystem::temp_directory_path() /
					   ("weird-cluster-autorefresh-" + std::to_string(tick) + "-" + std::to_string(seq++) + ext);
			}
			~TempAssetFile()
			{
				std::error_code ec;
				std::filesystem::remove(path, ec);
			}
		};

		TempAssetFile clusterFile(".weirdcluster");
		TempAssetFile sceneFile(".weirdscene");
		const std::string portableClusterName = clusterFile.path.filename().generic_string();

		// v1 cluster asset: dotA (-1, 0), dotB (1, 0), Spring connecting them, bound Line boneLine (material 3)
		{
			nlohmann::json cj1 = {
				{"version", 2},
				{"clusters", nlohmann::json::array()},
				{"entities",
				 {{{"id", 10},
				   {"dot", {{"isStatic", false}, {"materialId", 1}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {-1.0f, 0.0f}},
					 {"simulationId", 0},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {-1.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 20},
				   {"dot", {{"isStatic", false}, {"materialId", 2}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {1.0f, 0.0f}},
					 {"simulationId", 1},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {1.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 40},
				   {"shape",
					{{"combination", 0},
					 {"hasCollisions", false},
					 {"layer", 0},
					 {"material", 3},
					 {"order", 0},
					 {"parameters", {-1.0f, 0.0f, 1.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.0f}},
					 {"smoothFactor", 0.0f},
					 {"type", "Line"}}},
				   {"shapeParamBindings",
					{{{"param", 0}, {"source", "PosX"}, {"entityA", 10}, {"offset", 0.0f}, {"scale", 1.0f}},
					 {{"param", 1}, {"source", "PosY"}, {"entityA", 10}, {"offset", 0.0f}, {"scale", 1.0f}},
					 {{"param", 2}, {"source", "PosX"}, {"entityA", 20}, {"offset", 0.0f}, {"scale", 1.0f}},
					 {{"param", 3}, {"source", "PosY"}, {"entityA", 20}, {"offset", 0.0f}, {"scale", 1.0f}}}}}}},
				{"names",
				 {{{"name", "dotA"}, {"entityId", 10}},
				  {{"name", "dotB"}, {"entityId", 20}},
				  {{"name", "boneLine"}, {"entityId", 40}}}},
				{"entityTags", nlohmann::json::array()},
				{"physics",
				 {{"distanceConstraints", nlohmann::json::array()},
				  {"springs", {{{"entity", 30}, {"entityA", 10}, {"entityB", 20}, {"distance", 2.0f}, {"k", 0.5f}}}}}},
				{"materials2D", nlohmann::json::array()}};
			std::ofstream out(clusterFile.path);
			out << cj1.dump(2);
		}

		WeirdRenderer::Display::width = 800;
		WeirdRenderer::Display::height = 800;
		manager.setAssetsPath(ASSETS_PATH);
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-a");
		manager.loadScene(namePrefix + "-a");

		Entity savedDotAId = INVALID_ENTITY;
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			ClusterInstance& cluster = services.clusters().instantiate(clusterFile.path.string(), vec2(10.0f, 5.0f));
			const Entity dotA = cluster.getEntity("dotA");
			require(dotA != INVALID_ENTITY, "v1 cluster must resolve local name 'dotA'.");
			savedDotAId = dotA;

			// Apply scene overrides on dotA
			auto& rbA = registry.getComponent<RigidBody2D>(dotA);
			rbA.type = BodyType::Fixed;
			rbA.isFixed = true;
			registry.getComponent<Dot>(dotA).materialId = 9;
			services.clusters().markEntityOverride(dotA,
												   ClusterOverrideFlag::BodyType | ClusterOverrideFlag::DotMaterial);

			// Attach external spring from fixed external entity to dotA
			const Entity extAnchor = registry.createEntity();
			registry.addComponent<Transform>(extAnchor).position = vec3(10.0f, 8.0f, 0.0f);
			registry.addComponent<RigidBody2D>(extAnchor).type = BodyType::Fixed;
			services.names().setName(extAnchor, "ExtAnchor");
			const Entity extSpringEnt = registry.createEntity();
			auto& extSpring = registry.addComponent<Spring>(extSpringEnt);
			extSpring.entityA = extAnchor;
			extSpring.entityB = dotA;
			extSpring.restDistance = 3.0f;
			extSpring.stiffness = 0.8f;
			services.names().setName(extSpringEnt, "ExtSpring");

			SceneSerializer::save(scene, sceneFile.path.string());
		}

		// Overwrite cluster asset on disk with v2 WITHOUT re-saving the scene:
		// - dotA unchanged (Dynamic, material 1)
		// - dotB: Dot component removed, mass -> 4.0
		// - dotC added at (0, 0) with Dot(material 6) so assetCentroid remains (0, 0)
		// - boneLine material -> 8, bindings kept
		{
			nlohmann::json cj2 = {
				{"version", 2},
				{"clusters", nlohmann::json::array()},
				{"entities",
				 {{{"id", 10},
				   {"dot", {{"isStatic", false}, {"materialId", 1}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {-1.0f, 0.0f}},
					 {"simulationId", 0},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {-1.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 20},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 4.0f},
					 {"physicsPosition", {1.0f, 0.0f}},
					 {"simulationId", 1},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {1.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 25},
				   {"dot", {{"isStatic", false}, {"materialId", 6}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {0.0f, 0.0f}},
					 {"simulationId", 2},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {0.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 40},
				   {"shape",
					{{"combination", 0},
					 {"hasCollisions", false},
					 {"layer", 0},
					 {"material", 8},
					 {"order", 0},
					 {"parameters", {-1.0f, 0.0f, 1.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.0f}},
					 {"smoothFactor", 0.0f},
					 {"type", "Line"}}},
				   {"shapeParamBindings",
					{{{"param", 0}, {"source", "PosX"}, {"entityA", 10}, {"offset", 0.0f}, {"scale", 1.0f}},
					 {{"param", 1}, {"source", "PosY"}, {"entityA", 10}, {"offset", 0.0f}, {"scale", 1.0f}},
					 {{"param", 2}, {"source", "PosX"}, {"entityA", 20}, {"offset", 0.0f}, {"scale", 1.0f}},
					 {{"param", 3}, {"source", "PosY"}, {"entityA", 20}, {"offset", 0.0f}, {"scale", 1.0f}}}}}}},
				{"names",
				 {{{"name", "dotA"}, {"entityId", 10}},
				  {{"name", "dotB"}, {"entityId", 20}},
				  {{"name", "dotC"}, {"entityId", 25}},
				  {{"name", "boneLine"}, {"entityId", 40}}}},
				{"entityTags", nlohmann::json::array()},
				{"physics",
				 {{"distanceConstraints", nlohmann::json::array()},
				  {"springs", {{{"entity", 30}, {"entityA", 10}, {"entityB", 20}, {"distance", 2.0f}, {"k", 0.5f}}}}}},
				{"materials2D", nlohmann::json::array()}};
			std::ofstream out(clusterFile.path);
			out << cj2.dump(2);
		}

		// Load the unmodified .weirdscene: clusters must auto-refresh from v2 on disk
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-b", sceneFile.path.string());
		manager.loadScene(namePrefix + "-b");
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			require(services.clusters().getAll().size() == 1, "Scene load must restore cluster instance.");
			const ClusterInstance& cluster = services.clusters().getAll().front();
			require(cluster.assetPath == portableClusterName,
					"Auto-refreshed cluster must preserve its portable assetPath.");

			const Entity dotA = cluster.getEntity("dotA");
			const Entity dotB = cluster.getEntity("dotB");
			const Entity dotC = cluster.getEntity("dotC");
			const Entity boneLine = cluster.getEntity("boneLine");
			require(dotA != INVALID_ENTITY && dotB != INVALID_ENTITY && dotC != INVALID_ENTITY &&
						boneLine != INVALID_ENTITY,
					"Auto-refreshed scene load must expose v2 cluster entities including newly added dotC.");

			// Scene overrides preserved on dotA
			const auto& rbA = registry.getComponent<RigidBody2D>(dotA);
			require(rbA.type == BodyType::Fixed && rbA.isFixed,
					"Auto-refreshed cluster must preserve BodyType::Fixed override on dotA.");
			require(registry.getComponent<Dot>(dotA).materialId == 9,
					"Auto-refreshed cluster must preserve Dot material override on dotA.");

			// v2 edits reflected on dotB and dotC
			require(!registry.hasComponent<Dot>(dotB),
					"Auto-refreshed cluster must remove Dot component removed in v2 asset.");
			require(std::abs(registry.getComponent<RigidBody2D>(dotB).mass - 4.0f) < 1e-4f,
					"Auto-refreshed cluster must reflect updated mass on dotB.");
			require(registry.hasComponent<Dot>(dotC) && registry.getComponent<Dot>(dotC).materialId == 6,
					"Auto-refreshed cluster must include newly added dotC with material 6.");

			// v2 shape edit & synced bindings on boneLine
			const auto& line = registry.getComponent<Shape>(boneLine);
			const auto& lineBind = registry.getComponent<ShapeParamBindings>(boneLine);
			require(line.material == 8, "Auto-refreshed cluster must reflect updated boneLine material 8.");
			require(lineBind.slots[0].entityA == dotA && lineBind.slots[2].entityA == dotB,
					"Auto-refreshed cluster must rebind boneLine ShapeParamBindings to new dotA/dotB.");
			require(std::abs(line.parameters[0] - 9.0f) < 1e-3f && std::abs(line.parameters[1] - 5.0f) < 1e-3f &&
						std::abs(line.parameters[2] - 11.0f) < 1e-3f && std::abs(line.parameters[3] - 5.0f) < 1e-3f,
					"Auto-refreshed boneLine endpoints must sync to world positions (9, 5) -> (11, 5).");

			// External spring intact and rebound to new dotA
			const Entity extAnchor = services.names().getEntityByName("ExtAnchor");
			require(extAnchor != INVALID_ENTITY, "External anchor entity must survive auto-refresh on scene load.");
			Entity foundExtSpring = INVALID_ENTITY;
			registry.forEach<Spring>(
				[&](Entity e, Spring& sp)
				{
					if (sp.entityA == extAnchor)
						foundExtSpring = e;
				});
			require(foundExtSpring != INVALID_ENTITY, "External spring must survive auto-refresh on scene load.");
			require(registry.getComponent<Spring>(foundExtSpring).entityB == dotA,
					"External spring must rebind to the auto-refreshed dotA entity.");
		}

		// Verify outSourceEntityIds remapping stays accurate after auto-refresh
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-map");
		manager.loadScene(namePrefix + "-map");
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& services = *scene.services;
			std::unordered_map<Entity, Entity> newToSaved;
			SceneSerializer::load(scene, sceneFile.path.string(), nullptr, true, nullptr, &newToSaved);
			require(services.clusters().getAll().size() == 1, "Direct SceneSerializer::load must restore cluster.");
			const Entity dotA = services.clusters().getAll().front().getEntity("dotA");
			auto it = newToSaved.find(dotA);
			require(it != newToSaved.end() && it->second == savedDotAId,
					"outSourceEntityIds must map auto-refreshed dotA back to its saved scene entity ID.");
		}

		// Remove the .weirdcluster asset file and verify graceful fallback to baked v1 entities
		{
			std::error_code ec;
			std::filesystem::remove(clusterFile.path, ec);
		}
		manager.registerScene<InspectableScene<Scene>>(namePrefix + "-c", sceneFile.path.string());
		manager.loadScene(namePrefix + "-c");
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			require(services.clusters().getAll().size() == 1,
					"Missing cluster asset must still restore baked cluster metadata.");
			const ClusterInstance& cluster = services.clusters().getAll().front();
			const Entity dotA = cluster.getEntity("dotA");
			const Entity dotB = cluster.getEntity("dotB");
			const Entity dotC = cluster.getEntity("dotC");
			const Entity boneLine = cluster.getEntity("boneLine");
			require(dotA != INVALID_ENTITY && dotB != INVALID_ENTITY && boneLine != INVALID_ENTITY,
					"Missing cluster asset must fall back to baked v1 entities.");
			require(dotC == INVALID_ENTITY, "Missing cluster asset must not contain v2-only dotC.");
			require(registry.hasComponent<Dot>(dotB) && registry.getComponent<Dot>(dotB).materialId == 2 &&
						std::abs(registry.getComponent<RigidBody2D>(dotB).mass - 1.0f) < 1e-4f,
					"Fallback dotB must retain baked v1 Dot(material=2) and mass=1.0.");
			require(registry.getComponent<Shape>(boneLine).material == 3,
					"Fallback boneLine must retain baked v1 material=3.");
			const auto& rbA = registry.getComponent<RigidBody2D>(dotA);
			require(rbA.type == BodyType::Fixed && rbA.isFixed && registry.getComponent<Dot>(dotA).materialId == 9,
					"Fallback dotA must retain baked Fixed and material=9 overrides.");
			const Entity extAnchor = services.names().getEntityByName("ExtAnchor");
			Entity foundExtSpring = INVALID_ENTITY;
			registry.forEach<Spring>(
				[&](Entity e, Spring& sp)
				{
					if (sp.entityA == extAnchor)
						foundExtSpring = e;
				});
			require(extAnchor != INVALID_ENTITY && foundExtSpring != INVALID_ENTITY &&
						registry.getComponent<Spring>(foundExtSpring).entityB == dotA,
					"Fallback scene must keep external spring connected to baked dotA.");
		}
	}

	void testSceneSerializerBackgroundRoundTrip()
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);

		WeirdRenderer::Display::width = 800;
		WeirdRenderer::Display::height = 800;
		manager.setAssetsPath(ASSETS_PATH);
		manager.registerScene<InspectableScene<Scene>>("test-bg-src");
		manager.loadScene("test-bg-src");

		nlohmann::json savedJson;
		const std::string customCode = "vec3 getBackground(vec2 uv, vec2 worldPos) { return u_bgPrimaryColor.rgb; }";
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& bg = scene.services->render().getBackground();
			bg.type = BackgroundType::Custom;
			bg.primaryColor = vec4(0.12f, 0.34f, 0.56f, 0.78f);
			bg.secondaryColor = vec4(0.81f, 0.62f, 0.43f, 0.94f);
			bg.scale = 3.25f;
			bg.intensity = 1.75f;
			bg.parallax = 0.25f;
			bg.customShaderCode = customCode;
			savedJson = SceneSerializer::serializeToJson(scene);
		}

		require(savedJson.contains("background") && savedJson["background"].is_object(),
				"Serialized scene JSON must include a background object.");

		manager.registerScene<InspectableScene<Scene>>("test-bg-dst");
		manager.loadScene("test-bg-dst");
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			SceneSerializer::loadFromJson(scene, savedJson, "");
			const auto& bg = scene.services->render().getBackground();
			require(bg.type == BackgroundType::Custom, "Background type must round-trip.");
			require(std::abs(bg.primaryColor.r - 0.12f) < 1e-4f && std::abs(bg.primaryColor.g - 0.34f) < 1e-4f &&
						std::abs(bg.primaryColor.b - 0.56f) < 1e-4f && std::abs(bg.primaryColor.a - 0.78f) < 1e-4f,
					"Background primaryColor must round-trip.");
			require(std::abs(bg.secondaryColor.r - 0.81f) < 1e-4f && std::abs(bg.secondaryColor.g - 0.62f) < 1e-4f &&
						std::abs(bg.secondaryColor.b - 0.43f) < 1e-4f && std::abs(bg.secondaryColor.a - 0.94f) < 1e-4f,
					"Background secondaryColor must round-trip.");
			require(std::abs(bg.scale - 3.25f) < 1e-4f, "Background scale must round-trip.");
			require(std::abs(bg.intensity - 1.75f) < 1e-4f, "Background intensity must round-trip.");
			require(std::abs(bg.parallax - 0.25f) < 1e-4f, "Background parallax must round-trip.");
			require(bg.customShaderCode == customCode, "Background customShaderCode must round-trip.");
		}

		// Verify sub-load (outEntities != nullptr) does NOT overwrite scene background
		manager.registerScene<InspectableScene<Scene>>("test-bg-sub");
		manager.loadScene("test-bg-sub");
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& bg = scene.services->render().getBackground();
			bg.type = BackgroundType::Solid;
			bg.primaryColor = vec4(0.9f, 0.1f, 0.2f, 1.0f);
			bg.scale = 7.0f;
			bg.customShaderCode.clear();

			std::vector<Entity> loaded;
			SceneSerializer::loadFromJson(scene, savedJson, "", nullptr, false, &loaded);
			require(bg.type == BackgroundType::Solid && std::abs(bg.scale - 7.0f) < 1e-4f &&
						bg.customShaderCode.empty(),
					"Sub-load with outEntities must not overwrite scene background.");
		}

		// Verify JSON without background leaves defaults untouched
		manager.registerScene<InspectableScene<Scene>>("test-bg-missing");
		manager.loadScene("test-bg-missing");
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			const BackgroundParams expected = scene.services->render().getBackground();
			nlohmann::json noBgJson = savedJson;
			noBgJson.erase("background");
			SceneSerializer::loadFromJson(scene, noBgJson, "");
			const auto& bg = scene.services->render().getBackground();
			require(bg.type == expected.type && std::abs(bg.scale - expected.scale) < 1e-4f &&
						std::abs(bg.intensity - expected.intensity) < 1e-4f &&
						std::abs(bg.parallax - expected.parallax) < 1e-4f &&
						bg.customShaderCode == expected.customShaderCode,
					"Loading scene JSON without background must leave defaults untouched.");
		}
	}

	void testShapeToShapeParamBindingsLifecycle()
	{
		constexpr float kPi = 3.14159265358979323846f;
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);

		const std::string authorSceneName = "test-s2s-author";
		const std::string targetSceneName = "test-s2s-target";
		const std::string reloadSceneName = "test-s2s-json-reload";
		manager.registerScene<InspectableScene<Scene>>(authorSceneName);
		manager.registerScene<InspectableScene<Scene>>(targetSceneName);
		manager.registerScene<InspectableScene<Scene>>(reloadSceneName);

		const std::filesystem::path tempClusterPath =
			std::filesystem::temp_directory_path() / "weird_test_s2s_cluster.weirdcluster";
		struct TempFileGuard
		{
			std::filesystem::path path;
			~TempFileGuard()
			{
				std::error_code ec;
				std::filesystem::remove(path, ec);
			}
		} clusterGuard{tempClusterPath};

		// 1. Author cluster: DotA + DotB -> boneBox.SizeX (Distance * 0.5) -> linkedCircle.Radius (SizeX * 0.25 + 0.1)
		//    linkedCircle's PosX/PosY are UNBOUND at (2, 1) so cluster instantiate must still rotate/translate it.
		manager.loadScene(authorSceneName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			const Entity dotA = registry.createEntity();
			registry.addComponent<Transform>(dotA).position = vec3(-2.0f, 0.0f, 0.0f);
			registry.addComponent<Dot>(dotA).materialId = 1;
			registry.addComponent<RigidBody2D>(dotA).isFixed = true;
			services.names().setName(dotA, "dotA");

			const Entity dotB = registry.createEntity();
			registry.addComponent<Transform>(dotB).position = vec3(2.0f, 0.0f, 0.0f);
			registry.addComponent<Dot>(dotB).materialId = 2;
			registry.addComponent<RigidBody2D>(dotB).isFixed = true;
			services.names().setName(dotB, "dotB");

			// Create linkedCircle BEFORE boneBox to test reverse-order propagation on load/instantiate
			const Entity linkedEnt = registry.createEntity();
			auto& linked = registry.addComponent<Shape>(linkedEnt);
			linked.distanceFieldId = DefaultShapes::Circle;
			linked.hasCollisions = false;
			linked.parameters[DefaultShapes::Circle::PosX] = 2.0f;
			linked.parameters[DefaultShapes::Circle::PosY] = 1.0f;
			linked.parameters[DefaultShapes::Circle::Radius] = 0.0f;
			services.names().setName(linkedEnt, "linkedCircle");

			const Entity boxEnt = registry.createEntity();
			auto& box = registry.addComponent<Shape>(boxEnt);
			box.distanceFieldId = DefaultShapes::Box;
			box.hasCollisions = false;
			box.parameters[DefaultShapes::Box::SizeY] = 0.5f;
			auto& boxBind = registry.addComponent<ShapeParamBindings>(boxEnt);
			boxBind.slots[DefaultShapes::Box::SizeX] = {dotA, dotB, ShapeParamBindingSource::Distance, 0, 0, 0.0f,
														0.0f, 0.5f};
			services.names().setName(boxEnt, "boneBox");

			auto& linkedBind = registry.addComponent<ShapeParamBindings>(linkedEnt);
			linkedBind.slots[DefaultShapes::Circle::Radius] = {
				boxEnt, INVALID_ENTITY, ShapeParamBindingSource::ShapeParam, DefaultShapes::Box::SizeX, 0, 0.1f,
				0.0f,	0.25f};

			SceneSerializer::save(scene, tempClusterPath.string());
		}

		// 2. Instantiate rotated +90 deg CCW at (10, 5), verify remapping, unbound pos transform, chain sync, reload &
		// snapshot
		nlohmann::json serializedScene;
		manager.loadScene(targetSceneName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			auto& services = *scene.services;

			ClusterInstance& c1 =
				services.clusters().instantiate(tempClusterPath.string(), vec2(10.0f, 5.0f), kPi * 0.5f, "s2s_1");
			const uint32_t c1Id = c1.id;
			const Entity c1Box = c1.getEntity("boneBox");
			const Entity c1Linked = c1.getEntity("linkedCircle");
			require(c1Box != INVALID_ENTITY && c1Linked != INVALID_ENTITY,
					"Instantiated shape-to-shape cluster must contain boneBox and linkedCircle.");

			const auto& lb = registry.getComponent<ShapeParamBindings>(c1Linked);
			const auto& slot = lb.slots[DefaultShapes::Circle::Radius];
			require(slot.source == ShapeParamBindingSource::ShapeParam && slot.entityA == c1Box &&
						slot.sourceParam == DefaultShapes::Box::SizeX,
					"Cluster instantiate must remap ShapeParam entityA and preserve sourceParam.");

			const auto& ls = registry.getComponent<Shape>(c1Linked);
			// Unbound (2, 1) rotated +90 deg CCW -> (-1, 2) + (10, 5) = (9, 7)
			require(std::abs(ls.parameters[DefaultShapes::Circle::PosX] - 9.0f) < 1e-3f &&
						std::abs(ls.parameters[DefaultShapes::Circle::PosY] - 7.0f) < 1e-3f,
					"Shape with only non-position ShapeParam bindings must still transform on cluster instantiate.");
			// Distance(dotA, dotB)=4 -> boneBox.SizeX=2 -> linkedCircle.Radius = 2 * 0.25 + 0.1 = 0.6
			require(std::abs(ls.parameters[DefaultShapes::Circle::Radius] - 0.6f) < 1e-3f,
					"Chained Dot -> boneBox.SizeX -> linkedCircle.Radius must sync immediately on instantiate.");

			// Reload cluster and verify ShapeParam remapping + evaluation
			require(services.clusters().reloadInstance(c1Id, tempClusterPath.string()),
					"reloadInstance() must succeed for shape-to-shape cluster.");
			ClusterInstance* reloaded = services.clusters().getById(c1Id);
			require(reloaded != nullptr, "Reloaded cluster must exist.");
			const Entity rBox = reloaded->getEntity("boneBox");
			const Entity rLinked = reloaded->getEntity("linkedCircle");
			const auto& rSlot = registry.getComponent<ShapeParamBindings>(rLinked).slots[DefaultShapes::Circle::Radius];
			require(rSlot.source == ShapeParamBindingSource::ShapeParam && rSlot.entityA == rBox &&
						rSlot.sourceParam == DefaultShapes::Box::SizeX,
					"reloadInstance() must remap ShapeParam entityA and preserve sourceParam.");
			require(std::abs(registry.getComponent<Shape>(rLinked).parameters[DefaultShapes::Circle::Radius] - 0.6f) <
						1e-3f,
					"Reloaded shape-to-shape binding must evaluate to 0.6.");

			// Serialize scene JSON for round-trip check
			serializedScene = SceneSerializer::serializeToJson(scene);

			// Binary snapshot round-trip preserves sourceParam
			SnapshotFile snap;
			require(services.serialization().saveSnapshot(snap.path.string()),
					"Snapshot save must support ShapeParam bindings.");
			registry.getComponent<ShapeParamBindings>(rLinked).slots[DefaultShapes::Circle::Radius].sourceParam = 5;
			require(services.serialization().loadSnapshot(snap.path.string()),
					"Snapshot load must restore ShapeParam bindings.");
			require(
				registry.getComponent<ShapeParamBindings>(rLinked).slots[DefaultShapes::Circle::Radius].sourceParam ==
					DefaultShapes::Box::SizeX,
				"Snapshot restore must revert mutated ShapeParam sourceParam.");
		}

		// 3. Reload full scene JSON into a fresh scene and verify ShapeParam round-trip
		manager.loadScene(reloadSceneName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& registry = *scene.registry;
			SceneSerializer::loadFromJson(scene, serializedScene, "");

			bool foundLinked = false;
			auto bindArr = registry.getComponentArray<ShapeParamBindings>();
			if (bindArr)
			{
				for (size_t i = 0; i < bindArr->getSize(); ++i)
				{
					Entity e = bindArr->getEntityAtIdx(i);
					const auto& b = bindArr->getDataAtIdx(i);
					const auto& s = b.slots[DefaultShapes::Circle::Radius];
					if (s.source == ShapeParamBindingSource::ShapeParam)
					{
						foundLinked = true;
						require(s.sourceParam == DefaultShapes::Box::SizeX && registry.isEntityAlive(s.entityA) &&
									registry.hasComponent<Shape>(s.entityA),
								"Scene JSON round-trip must preserve ShapeParam sourceParam and valid target Shape.");
						require(std::abs(registry.getComponent<Shape>(e).parameters[DefaultShapes::Circle::Radius] -
										 0.6f) < 1e-3f,
								"Scene JSON round-trip must evaluate chained ShapeParam binding.");
					}
				}
			}
			require(foundLinked, "Scene JSON round-trip must restore ShapeParam binding.");
		}
	}

	void testClusterStableIdsAndReloadBindingEdgeCases()
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);

		const std::string editScene1 = "test-stable-edit1";
		const std::string editScene2 = "test-stable-edit2";
		const std::string editScene3 = "test-stable-edit3";
		const std::string editScene4 = "test-stable-edit4";
		const std::string worldSceneName = "test-stable-world";
		manager.registerScene<InspectableScene<Scene>>(editScene1);
		manager.registerScene<InspectableScene<Scene>>(editScene2);
		manager.registerScene<InspectableScene<Scene>>(editScene3);
		manager.registerScene<InspectableScene<Scene>>(editScene4);
		manager.registerScene<InspectableScene<Scene>>(worldSceneName);

		const std::filesystem::path tempClusterV1 =
			std::filesystem::temp_directory_path() / "weird_test_stable_v1.weirdcluster";
		const std::filesystem::path tempClusterV2 =
			std::filesystem::temp_directory_path() / "weird_test_stable_v2.weirdcluster";
		const std::filesystem::path tempClusterV3 =
			std::filesystem::temp_directory_path() / "weird_test_stable_v3.weirdcluster";
		const std::filesystem::path tempClusterV4 =
			std::filesystem::temp_directory_path() / "weird_test_stable_v4.weirdcluster";
		struct TempFilesGuard
		{
			std::vector<std::filesystem::path> paths;
			~TempFilesGuard()
			{
				std::error_code ec;
				for (const auto& p : paths)
				{
					std::filesystem::remove(p, ec);
				}
			}
		} clusterGuard{{tempClusterV1, tempClusterV2, tempClusterV3, tempClusterV4}};

		auto addDot = [](Registry& reg, vec2 pos) -> Entity
		{
			Entity e = reg.createEntity();
			reg.addComponent<Transform>(e).position = vec3(pos.x, pos.y, 0.0f);
			reg.addComponent<Dot>(e).materialId = 1;
			reg.addComponent<RigidBody2D>(e).isFixed = true;
			return e;
		};

		// 1. Author v1 cluster with 5 unnamed dots (stable IDs 10..14) + 1 internal shape (stable ID 15)
		manager.loadScene(editScene1);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			std::unordered_map<Entity, Entity> stableIds;
			const Entity d0 = addDot(reg, vec2(-4.0f, 0.0f));
			const Entity d1 = addDot(reg, vec2(-2.0f, 0.0f));
			const Entity d2 = addDot(reg, vec2(0.0f, 0.0f));
			const Entity d3 = addDot(reg, vec2(2.0f, 0.0f));
			const Entity d4 = addDot(reg, vec2(4.0f, 0.0f));
			const Entity s0 = reg.createEntity();
			auto& shape = reg.addComponent<Shape>(s0);
			shape.distanceFieldId = DefaultShapes::Circle;
			shape.hasCollisions = false;
			shape.parameters[DefaultShapes::Circle::Radius] = 0.5f;

			stableIds[d0] = Entity{10};
			stableIds[d1] = Entity{11};
			stableIds[d2] = Entity{12};
			stableIds[d3] = Entity{13};
			stableIds[d4] = Entity{14};
			stableIds[s0] = Entity{15};
			SceneSerializer::save(scene, tempClusterV1.string(), &stableIds);
		}

		// Simulate ClusterEditor sessions: load previous revision -> preserve monotonic stable IDs -> delete/add ->
		// save
		uint32_t monotonicNextId = 16;
		auto editClusterFile = [&](const std::string& editSceneName, const std::filesystem::path& inPath,
								   const std::filesystem::path& outPath, const std::vector<uint32_t>& deleteSourceIds,
								   const std::vector<vec2>& addDotPositions)
		{
			manager.loadScene(editSceneName);
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			std::vector<Entity> loadedEnts;
			std::unordered_map<Entity, Entity> loadedSourceIds;
			SceneSerializer::load(scene, inPath.string(), nullptr, false, &loadedEnts, &loadedSourceIds);

			for (const auto& [rtEnt, srcId] : loadedSourceIds)
			{
				if (srcId.id >= monotonicNextId)
				{
					monotonicNextId = srcId.id + 1;
				}
			}

			for (uint32_t delSrc : deleteSourceIds)
			{
				for (auto it = loadedSourceIds.begin(); it != loadedSourceIds.end();)
				{
					if (it->second.id == delSrc)
					{
						Entity rt = it->first;
						it = loadedSourceIds.erase(it);
						reg.destroyEntity(rt);
					}
					else
					{
						++it;
					}
				}
			}
			reg.freeRemovedComponents();

			for (vec2 p : addDotPositions)
			{
				Entity added = addDot(reg, p);
				loadedSourceIds[added] = Entity{monotonicNextId++};
			}

			SceneSerializer::save(scene, outPath.string(), &loadedSourceIds);
		};

		// v2: Delete lower-index dot (10) and higher-index dot (14)
		editClusterFile(editScene2, tempClusterV1, tempClusterV2, {10, 14}, {});
		// v3: Reopen v2 and add two brand-new dots back at completely different positions
		editClusterFile(editScene3, tempClusterV2, tempClusterV3, {}, {vec2(-6.0f, 5.0f), vec2(6.0f, -5.0f)});
		// v4: Delete bound dot 11 (-2, 0) and add another brand-new dot (must NOT hijack ID 11!)
		editClusterFile(editScene4, tempClusterV3, tempClusterV4, {11}, {vec2(10.0f, 10.0f)});

		// 2. Load world scene, instantiate v1, attach external 2-dot binding + external spring + internal override
		manager.loadScene(worldSceneName);
		{
			auto& worldScene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& worldReg = *worldScene.registry;
			auto& worldSvc = *worldScene.services;

			auto findMemberBySourceId = [](const ClusterInstance& c, uint32_t srcId) -> Entity
			{
				for (const auto& [ent, sId] : c.sourceEntityIds)
				{
					if (sId.id == srcId)
					{
						return ent;
					}
				}
				return INVALID_ENTITY;
			};

			ClusterInstance& c1 = worldSvc.clusters().instantiate(tempClusterV1.string(), vec2(0.0f, 0.0f), 0.0f, "c1");
			const uint32_t c1Id = c1.id;
			const Entity c1D0 = findMemberBySourceId(c1, 10);
			const Entity c1D1 = findMemberBySourceId(c1, 11);
			const Entity c1D2 = findMemberBySourceId(c1, 12);
			const Entity c1D3 = findMemberBySourceId(c1, 13);
			const Entity c1Shape = findMemberBySourceId(c1, 15);
			require(c1D0 != INVALID_ENTITY && c1D1 != INVALID_ENTITY && c1D2 != INVALID_ENTITY &&
						c1D3 != INVALID_ENTITY && c1Shape != INVALID_ENTITY,
					"All 5 dots and internal shape must be mapped by sourceEntityIds.");

			// External standalone shape bound to Dot 11 (-2, 0) and Dot 13 (2, 0)
			const Entity extShapeEnt = worldReg.createEntity();
			auto& extShape = worldReg.addComponent<Shape>(extShapeEnt);
			extShape.distanceFieldId = DefaultShapes::Circle;
			extShape.hasCollisions = false;
			auto& extBind = worldReg.addComponent<ShapeParamBindings>(extShapeEnt);
			extBind.slots[0] = {c1D1, c1D3, ShapeParamBindingSource::MidPosX, 0, 0, 0.0f, 0.0f, 0.5f};
			extBind.slots[2] = {c1D1, c1D3, ShapeParamBindingSource::Distance, 0, 0, 0.0f, 0.0f, 1.0f};

			// External anchor + spring connected to Dot 11 (-2, 0)
			const Entity extAnchor = addDot(worldReg, vec2(-2.0f, 5.0f));
			const Entity extSpringEnt = worldReg.createEntity();
			auto& extSpring = worldReg.addComponent<Spring>(extSpringEnt);
			extSpring.entityA = extAnchor;
			extSpring.entityB = c1D1;
			extSpring.restDistance = 5.0f;
			extSpring.stiffness = 0.5f;

			// Override ShapeParamBindings on internal cluster shape: slot 0 -> Dot 10 (deleted in v2), slot 1 -> Dot 12
			auto& ovBind = worldReg.addComponent<ShapeParamBindings>(c1Shape);
			ovBind.slots[0] = {c1D0, INVALID_ENTITY, ShapeParamBindingSource::PosX, 0, 0, 0.0f, 0.0f, 1.0f};
			ovBind.slots[1] = {c1D2, INVALID_ENTITY, ShapeParamBindingSource::PosY, 0, 0, 0.0f, 0.0f, 1.0f};
			worldSvc.clusters().markEntityOverride(c1Shape, ClusterOverrideFlag::ShapeParamBindings);
			ShapeBindingSystem::update(worldReg);

			// 3. Reload v2 (deleted lower-index Dot 10 & higher-index Dot 14)
			require(worldSvc.clusters().reloadInstance(c1Id, tempClusterV2.string()), "Reload to v2 must succeed.");
			ClusterInstance* r2 = worldSvc.clusters().getById(c1Id);
			require(r2 != nullptr, "Cluster must remain registered after v2 reload.");
			const Entity v2D1 = findMemberBySourceId(*r2, 11);
			const Entity v2D2 = findMemberBySourceId(*r2, 12);
			const Entity v2D3 = findMemberBySourceId(*r2, 13);
			const Entity v2Shape = findMemberBySourceId(*r2, 15);
			require(v2D1 != INVALID_ENTITY && v2D2 != INVALID_ENTITY && v2D3 != INVALID_ENTITY &&
						v2Shape != INVALID_ENTITY,
					"Surviving stable IDs 11, 12, 13, 15 must persist in v2.");
			const auto& extBindV2 = worldReg.getComponent<ShapeParamBindings>(extShapeEnt);
			require(extBindV2.slots[0].entityA == v2D1 && extBindV2.slots[0].entityB == v2D3 &&
						extBindV2.slots[2].entityA == v2D1 && extBindV2.slots[2].entityB == v2D3,
					"External 2-dot bindings must remap to dots 11 and 13 after deleting dots 10 and 14.");
			require(worldReg.isEntityAlive(extSpringEnt) && worldReg.getComponent<Spring>(extSpringEnt).entityB == v2D1,
					"External spring must remap to dot 11 after deleting dots 10 and 14.");
			const auto& ovBindV2 = worldReg.getComponent<ShapeParamBindings>(v2Shape);
			require(ovBindV2.slots[0].source == ShapeParamBindingSource::None &&
						ovBindV2.slots[0].entityA == INVALID_ENTITY,
					"Overridden cluster binding targeting deleted dot 10 must be cleared (no recycled ID hijack).");
			require(ovBindV2.slots[1].source == ShapeParamBindingSource::PosY && ovBindV2.slots[1].entityA == v2D2,
					"Overridden cluster binding targeting surviving dot 12 must remap cleanly.");

			// 4. Reload v3 (reopened v2 + added two brand-new dots back — the exact delete+readd bug!)
			require(worldSvc.clusters().reloadInstance(c1Id, tempClusterV3.string()), "Reload to v3 must succeed.");
			ClusterInstance* r3 = worldSvc.clusters().getById(c1Id);
			require(r3 != nullptr, "Cluster must remain registered after v3 reload.");
			const Entity v3D1 = findMemberBySourceId(*r3, 11);
			const Entity v3D3 = findMemberBySourceId(*r3, 13);
			require(v3D1 != INVALID_ENTITY && v3D3 != INVALID_ENTITY,
					"Stable IDs 11 and 13 must survive reopen + add-back.");
			const auto& extBindV3 = worldReg.getComponent<ShapeParamBindings>(extShapeEnt);
			require(extBindV3.slots[0].entityA == v3D1 && extBindV3.slots[0].entityB == v3D3 &&
						extBindV3.slots[2].entityA == v3D1 && extBindV3.slots[2].entityB == v3D3,
					"External bindings must still target dots 11 and 13 after reopening and adding new dots back.");
			require(std::abs(worldReg.getComponent<Shape>(extShapeEnt).parameters[2] - 4.0f) < 1e-3f,
					"Distance between bound dots (-2,0) and (2,0) must remain 4.0 after adding new dots.");
			require(worldReg.isEntityAlive(extSpringEnt) && worldReg.getComponent<Spring>(extSpringEnt).entityB == v3D1,
					"External spring must still target dot 11 after adding new dots.");

			// 5. Reload v4 (deleted bound dot 11 while adding a brand-new dot -> external 2-dot slot must clear
			// cleanly)
			require(worldSvc.clusters().reloadInstance(c1Id, tempClusterV4.string()), "Reload to v4 must succeed.");
			const auto& extBindV4 = worldReg.getComponent<ShapeParamBindings>(extShapeEnt);
			require(extBindV4.slots[0].source == ShapeParamBindingSource::None &&
						extBindV4.slots[0].entityA == INVALID_ENTITY && extBindV4.slots[0].entityB == INVALID_ENTITY &&
						extBindV4.slots[2].source == ShapeParamBindingSource::None &&
						extBindV4.slots[2].entityA == INVALID_ENTITY && extBindV4.slots[2].entityB == INVALID_ENTITY,
					"Deleting Dot A of an external 2-dot binding must completely clear the slot (both A and B).");
			require(!worldReg.isEntityAlive(extSpringEnt),
					"External spring to deleted cluster dot 11 must be destroyed on reload.");

			// 6. Cross-cluster external binding (Dot 13 from Cluster 1 + Dot 13 from Cluster 2)
			ClusterInstance& c2 =
				worldSvc.clusters().instantiate(tempClusterV4.string(), vec2(20.0f, 0.0f), 0.0f, "c2");
			const uint32_t c2Id = c2.id;
			ClusterInstance* c1Ptr = worldSvc.clusters().getById(c1Id);
			const Entity c1Target = findMemberBySourceId(*c1Ptr, 13);
			const Entity c2Target = findMemberBySourceId(c2, 13);
			require(c1Target != INVALID_ENTITY && c2Target != INVALID_ENTITY,
					"Both clusters must expose stable Dot 13.");

			auto& crossBind = worldReg.getComponent<ShapeParamBindings>(extShapeEnt);
			crossBind.slots[0] = {c1Target, c2Target, ShapeParamBindingSource::Distance, 0, 0, 0.0f, 0.0f, 1.0f};
			require(worldSvc.clusters().reloadInstance(c1Id, tempClusterV4.string()),
					"Cross-cluster reload of Cluster 1 must succeed.");
			const Entity c1ReloadedTarget = findMemberBySourceId(*worldSvc.clusters().getById(c1Id), 13);
			require(worldReg.getComponent<ShapeParamBindings>(extShapeEnt).slots[0].entityA == c1ReloadedTarget &&
						worldReg.getComponent<ShapeParamBindings>(extShapeEnt).slots[0].entityB == c2Target,
					"Reloading Cluster 1 must remap only entityA while preserving Cluster 2's entityB.");

			require(worldSvc.clusters().reloadInstance(c2Id, tempClusterV4.string()),
					"Cross-cluster reload of Cluster 2 must succeed.");
			const Entity c2ReloadedTarget = findMemberBySourceId(*worldSvc.clusters().getById(c2Id), 13);
			require(worldReg.getComponent<ShapeParamBindings>(extShapeEnt).slots[0].entityA == c1ReloadedTarget &&
						worldReg.getComponent<ShapeParamBindings>(extShapeEnt).slots[0].entityB == c2ReloadedTarget,
					"Reloading Cluster 2 must remap only entityB while preserving Cluster 1's entityA.");
		}
	}

	void testClusterMoveToAndShapeOnlyLifecycle(bool threaded)
	{
		constexpr float kPi = 3.14159265358979323846f;
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = threaded;
		manager.setPhysicsSettings(settings);
		manager.setAssetsPath(ASSETS_PATH);

		const std::string suffix = threaded ? "threaded" : "single";
		const std::string physSceneName = "test-moveto-phys-" + suffix;
		const std::string shapeAuthorName = "test-moveto-shape-author-" + suffix;
		const std::string shapeWorldName = "test-moveto-shape-world-" + suffix;
		manager.registerScene<InspectableScene<Scene>>(physSceneName);
		manager.registerScene<InspectableScene<Scene>>(shapeAuthorName);
		manager.registerScene<InspectableScene<Scene>>(shapeWorldName);

		const std::filesystem::path tempPhysCluster =
			std::filesystem::temp_directory_path() / ("weird_test_moveto_phys_" + suffix + ".weirdcluster");
		const std::filesystem::path tempShapeOnlyCluster =
			std::filesystem::temp_directory_path() / ("weird_test_moveto_shapeonly_" + suffix + ".weirdcluster");
		struct TempCleanup
		{
			std::vector<std::filesystem::path> paths;
			~TempCleanup()
			{
				std::error_code ec;
				for (const auto& p : paths)
					std::filesystem::remove(p, ec);
			}
		} cleanup{{tempPhysCluster, tempShapeOnlyCluster}};

		// 1. Author a physics cluster (2 dots + 1 bound visual Box with unbound Angle) and test moveTo() sync
		{
			nlohmann::json cj = {
				{"version", 2},
				{"clusters", nlohmann::json::array()},
				{"entities",
				 {{{"id", 10},
				   {"dot", {{"isStatic", false}, {"materialId", 1}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {-1.0f, 0.0f}},
					 {"simulationId", 0},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {-1.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 20},
				   {"dot", {{"isStatic", false}, {"materialId", 1}}},
				   {"rigidBody2D",
					{{"bodyType", 0},
					 {"enableCollision", true},
					 {"enableShapeCollision", true},
					 {"mass", 1.0f},
					 {"physicsPosition", {1.0f, 0.0f}},
					 {"simulationId", 1},
					 {"velocity", {0.0f, 0.0f}}}},
				   {"transform",
					{{"position", {1.0f, 0.0f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", 30},
				   {"shape",
					{{"combination", 0},
					 {"hasCollisions", false},
					 {"layer", 0},
					 {"material", 2},
					 {"order", 0},
					 {"parameters", {0.0f, 0.0f, 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f}},
					 {"smoothFactor", 0.0f},
					 {"type", "Box"}}},
				   {"shapeParamBindings",
					{{{"param", 0}, {"source", "MidPosX"}, {"entityA", 10}, {"entityB", 20}, {"scale", 0.5f}},
					 {{"param", 1}, {"source", "MidPosY"}, {"entityA", 10}, {"entityB", 20}, {"scale", 0.5f}}}}}}},
				{"names",
				 {{{"name", "dotA"}, {"entityId", 10}},
				  {{"name", "dotB"}, {"entityId", 20}},
				  {{"name", "bodyBox"}, {"entityId", 30}}}},
				{"entityTags", nlohmann::json::array()},
				{"physics",
				 {{"distanceConstraints", nlohmann::json::array()},
				  {"springs", {{{"entity", 25}, {"entityA", 10}, {"entityB", 20}, {"distance", 2.0f}, {"k", 0.5f}}}}}},
				{"materials2D", nlohmann::json::array()}};
			std::ofstream out(tempPhysCluster);
			out << cj.dump(2);
		}

		manager.loadScene(physSceneName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			auto& svc = *scene.services;

			// Exercise atomic tuning setters while physics thread may be active
			svc.physics().setGravity(0.0f);
			svc.physics().setDamping(0.05f);
			svc.physics().setFriction(0.35f);
			require(std::abs(svc.physics().getGravity()) < 1e-5f &&
						std::abs(svc.physics().getDamping() - 0.05f) < 1e-5f &&
						std::abs(svc.physics().getFriction() - 0.35f) < 1e-5f,
					"Atomic PhysicsService gravity/damping/friction getters must reflect updates immediately.");

			ClusterInstance& cluster =
				svc.clusters().instantiate(tempPhysCluster.string(), vec2(0.0f, 0.0f), 0.0f, "p");
			const Entity dotA = cluster.getEntity("dotA");
			const Entity dotB = cluster.getEntity("dotB");
			const Entity box = cluster.getEntity("bodyBox");

			// Give bodies velocity/pending forces and clear visual Box dirty flag before moveTo()
			auto& rbA = reg.getComponent<RigidBody2D>(dotA);
			auto& rbB = reg.getComponent<RigidBody2D>(dotB);
			rbA.velocity = vec2(12.0f, -6.0f);
			rbA.pendingImpulseForce = vec2(5.0f, 2.0f);
			rbA.pendingContinuousForce = vec2(3.0f, -1.0f);
			rbB.velocity = vec2(12.0f, -6.0f);
			reg.setComponentDirty(rbA, true);
			reg.setComponentDirty(rbB, true);
			reg.setComponentDirty(reg.getComponent<Shape>(box), false);

			// Teleport cluster and reset velocities: Simulation2D read buffers must reflect target immediately
			svc.clusters().moveTo(cluster, vec2(25.0f, 15.0f), true);

			const vec2 centroidAfter = svc.clusters().computeCentroid(cluster);
			require(std::abs(centroidAfter.x - 25.0f) < 1e-3f && std::abs(centroidAfter.y - 15.0f) < 1e-3f,
					"computeCentroid() must match target position immediately after moveTo().");
			require(rbA.velocity == vec2(0.0f) && rbA.pendingImpulseForce == vec2(0.0f) &&
						rbA.pendingContinuousForce == vec2(0.0f) && rbB.velocity == vec2(0.0f),
					"moveTo(..., resetVelocities=true) must clear velocities and pending forces.");
			require(!reg.isComponentDirty(reg.getComponent<Shape>(box)),
					"Visual Box with bound PosX/PosY and unbound Angle must not be dirtied by zero-rotation moveTo().");

			const nlohmann::json snapJson = SceneSerializer::serializeToJson(scene);
			vec2 simCentroid(0.0f);
			int simCount = 0;
			for (const auto& ej : snapJson["entities"])
			{
				if (ej.contains("rigidBody2D") && ej["rigidBody2D"].contains("physicsPosition"))
				{
					simCentroid.x += ej["rigidBody2D"]["physicsPosition"][0].get<float>();
					simCentroid.y += ej["rigidBody2D"]["physicsPosition"][1].get<float>();
					++simCount;
				}
			}
			require(simCount == 2 && std::abs(simCentroid.x * 0.5f - 25.0f) < 1e-2f &&
						std::abs(simCentroid.y * 0.5f - 15.0f) < 1e-2f,
					"Simulation2D read positions must reflect moveTo() immediately before the next frame.");

			// Verify atomic tuning settings & moved state survive snapshot capture/restore round-trip
			SnapshotFile snap;
			require(svc.serialization().saveSnapshot(snap.path.string()), "Snapshot save after moveTo must succeed.");
			svc.physics().setGravity(-9.8f);
			svc.physics().setDamping(0.2f);
			svc.physics().setFriction(0.9f);
			require(svc.serialization().loadSnapshot(snap.path.string()), "Snapshot load after moveTo must succeed.");
			require(std::abs(svc.physics().getGravity()) < 1e-5f &&
						std::abs(svc.physics().getDamping() - 0.05f) < 1e-5f &&
						std::abs(svc.physics().getFriction() - 0.35f) < 1e-5f,
					"Snapshot round-trip must preserve atomic gravity/damping/friction values.");
			const vec2 centroidRestored = svc.clusters().computeCentroid(cluster);
			require(std::abs(centroidRestored.x - 25.0f) < 1e-2f && std::abs(centroidRestored.y - 15.0f) < 1e-2f,
					"Snapshot round-trip must preserve moved cluster position.");
		}

		// 2. Author an off-center shape-only cluster (no Transform entities):
		//    circleA at (8, 0), circleB at (12, 0) with Radius bound to circleA.Radius -> assetCentroid = (10, 0)
		manager.loadScene(shapeAuthorName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			auto& svc = *scene.services;

			const Entity cA = reg.createEntity();
			auto& sA = reg.addComponent<Shape>(cA);
			sA.distanceFieldId = DefaultShapes::Circle;
			sA.hasCollisions = false;
			sA.parameters[DefaultShapes::Circle::PosX] = 8.0f;
			sA.parameters[DefaultShapes::Circle::PosY] = 0.0f;
			sA.parameters[DefaultShapes::Circle::Radius] = 1.5f;
			svc.names().setName(cA, "circleA");

			const Entity cB = reg.createEntity();
			auto& sB = reg.addComponent<Shape>(cB);
			sB.distanceFieldId = DefaultShapes::Circle;
			sB.hasCollisions = false;
			sB.parameters[DefaultShapes::Circle::PosX] = 12.0f;
			sB.parameters[DefaultShapes::Circle::PosY] = 0.0f;
			sB.parameters[DefaultShapes::Circle::Radius] = 0.0f;
			auto& bB = reg.addComponent<ShapeParamBindings>(cB);
			bB.slots[DefaultShapes::Circle::Radius] = {
				cA,	 INVALID_ENTITY, ShapeParamBindingSource::ShapeParam, DefaultShapes::Circle::Radius, 0, 0.0f, 0.0f,
				0.5f};
			svc.names().setName(cB, "circleB");

			SceneSerializer::save(scene, tempShapeOnlyCluster.string());
		}

		// 3. Instantiate rotated +90 deg CCW -> moveTo -> reloadInstance: centroid & world positions must stay exact
		manager.loadScene(shapeWorldName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			auto& svc = *scene.services;

			ClusterInstance& sc =
				svc.clusters().instantiate(tempShapeOnlyCluster.string(), vec2(5.0f, 0.0f), kPi * 0.5f, "prop");
			const uint32_t scId = sc.id;
			const Entity cA = sc.getEntity("circleA");
			const Entity cB = sc.getEntity("circleB");
			// Asset centroid (10, 0): cA rel (-2,0) rot +90 -> (0,-2) + (10,0) + (5,0) = (15,-2); cB = (15,+2)
			const auto& sA = reg.getComponent<Shape>(cA);
			const auto& sB = reg.getComponent<Shape>(cB);
			require(std::abs(sA.parameters[0] - 15.0f) < 1e-3f && std::abs(sA.parameters[1] - (-2.0f)) < 1e-3f &&
						std::abs(sB.parameters[0] - 15.0f) < 1e-3f && std::abs(sB.parameters[1] - 2.0f) < 1e-3f,
					"Shape-only cluster instantiate() must rotate around its shape centroid, including shapes with "
					"non-position bindings.");
			require(std::abs(sB.parameters[DefaultShapes::Circle::Radius] - 0.75f) < 1e-4f,
					"Shape-only cluster Radius binding must evaluate on instantiate().");

			const vec2 initCentroid = svc.clusters().computeCentroid(sc);
			require(std::abs(initCentroid.x - 15.0f) < 1e-3f && std::abs(initCentroid.y) < 1e-3f,
					"computeCentroid() must include shapes whose position params are unbound even when Radius is "
					"bound.");

			svc.clusters().moveTo(sc, vec2(20.0f, 3.0f));
			require(std::abs(sA.parameters[0] - 20.0f) < 1e-3f && std::abs(sA.parameters[1] - 1.0f) < 1e-3f &&
						std::abs(sB.parameters[0] - 20.0f) < 1e-3f && std::abs(sB.parameters[1] - 5.0f) < 1e-3f,
					"moveTo() must translate shape-only cluster cleanly to (20, 3).");

			require(svc.clusters().reloadInstance(scId, tempShapeOnlyCluster.string()),
					"reloadInstance() must succeed for shape-only cluster.");
			ClusterInstance* reloaded = svc.clusters().getById(scId);
			const auto& rA = reg.getComponent<Shape>(reloaded->getEntity("circleA"));
			const auto& rB = reg.getComponent<Shape>(reloaded->getEntity("circleB"));
			require(std::abs(rA.parameters[0] - 20.0f) < 1e-3f && std::abs(rA.parameters[1] - 1.0f) < 1e-3f &&
						std::abs(rB.parameters[0] - 20.0f) < 1e-3f && std::abs(rB.parameters[1] - 5.0f) < 1e-3f,
					"reloadInstance() on moved & rotated shape-only cluster must preserve exact world positions.");

			// Programmatic (unnamed custom) SDF shape cluster must not drift on repeated moveTo() calls
			using namespace SDF;
			ShapeId progId = svc.shapes().registerSDF(sdCircle(translate(point(), {var(0), var(1)}), var(2)));
			const Entity progEnt = reg.createEntity();
			auto& progShape = reg.addComponent<Shape>(progEnt);
			progShape.distanceFieldId = progId;
			progShape.hasCollisions = false;
			progShape.parameters[0] = 4.0f;
			progShape.parameters[1] = -2.0f;
			progShape.parameters[2] = 1.0f;
			ClusterInstance progCluster;
			progCluster.id = 99;
			progCluster.name = "prog";
			progCluster.entities.push_back(progEnt);
			ClusterInstance& addedProg = svc.clusters().addInstance(std::move(progCluster));
			svc.clusters().moveTo(addedProg, vec2(10.0f, 6.0f));
			svc.clusters().moveTo(addedProg, vec2(10.0f, 6.0f));
			require(std::abs(progShape.parameters[0] - 10.0f) < 1e-3f &&
						std::abs(progShape.parameters[1] - 6.0f) < 1e-3f,
					"Repeated moveTo() on programmatic SDF shape cluster must converge without drifting.");
		}
	}

	void testClusterDestroyOrderAndSerializerEdgeCases()
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);
		manager.setAssetsPath(ASSETS_PATH);

		const std::string sceneName = "test-cluster-edges-main";
		const std::string inMemName = "test-cluster-edges-inmem";
		const std::string overrideName = "test-cluster-edges-override";
		manager.registerScene<InspectableScene<Scene>>(sceneName);
		manager.registerScene<InspectableScene<Scene>>(inMemName);
		manager.registerScene<InspectableScene<Scene>>(overrideName);

		const std::filesystem::path clusterV1 =
			std::filesystem::temp_directory_path() / "weird_test_order_v1.weirdcluster";
		const std::filesystem::path clusterV2 =
			std::filesystem::temp_directory_path() / "weird_test_order_v2.weirdcluster";
		const std::filesystem::path subFile = std::filesystem::temp_directory_path() / "weird_test_subfile.weirdscene";
		struct TempCleanup
		{
			std::vector<std::filesystem::path> paths;
			~TempCleanup()
			{
				std::error_code ec;
				for (const auto& p : paths)
					std::filesystem::remove(p, ec);
			}
		} cleanup{{clusterV1, clusterV2, subFile}};

		// v1 cluster: 1 dot (id 10) + 1 Box bound to dot (id 20, layer 0, order 0)
		auto writeClusterFile = [](const std::filesystem::path& path, bool includeSecondShape)
		{
			nlohmann::json entities = {
				{{"id", 10},
				 {"dot", {{"isStatic", false}, {"materialId", 1}}},
				 {"rigidBody2D",
				  {{"bodyType", 2},
				   {"enableCollision", true},
				   {"enableShapeCollision", true},
				   {"mass", 1.0f},
				   {"physicsPosition", {0.0f, 0.0f}},
				   {"simulationId", 0},
				   {"velocity", {0.0f, 0.0f}}}},
				 {"transform",
				  {{"position", {0.0f, 0.0f, 0.0f}}, {"rotation", {0.0f, 0.0f, 0.0f}}, {"scale", {1.0f, 1.0f, 1.0f}}}}},
				{{"id", 20},
				 {"shape",
				  {{"combination", 0},
				   {"hasCollisions", false},
				   {"layer", 0},
				   {"material", 2},
				   {"order", 0},
				   {"parameters", {1.0f, 2.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
				   {"smoothFactor", 0.0f},
				   {"type", "Box"}}},
				 {"shapeParamBindings",
				  {{{"param", 0}, {"source", "PosX"}, {"entityA", 10}, {"offset", 0.0f}, {"scale", 1.0f}},
				   {{"param", 1}, {"source", "PosY"}, {"entityA", 10}, {"offset", 0.0f}, {"scale", 1.0f}}}}}};
			nlohmann::json names = {{{"name", "dot"}, {"entityId", 10}}, {{"name", "box"}, {"entityId", 20}}};
			if (includeSecondShape)
			{
				entities.push_back({{"id", 21},
									{"shape",
									 {{"combination", 0},
									  {"hasCollisions", false},
									  {"layer", 0},
									  {"material", 3},
									  {"order", 1},
									  {"parameters", {0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
									  {"smoothFactor", 0.0f},
									  {"type", "Circle"}}}});
				names.push_back({{"name", "extraCircle"}, {"entityId", 21}});
			}
			nlohmann::json cj = {
				{"version", 2},
				{"clusters", nlohmann::json::array()},
				{"entities", std::move(entities)},
				{"names", std::move(names)},
				{"entityTags", nlohmann::json::array()},
				{"physics", {{"distanceConstraints", nlohmann::json::array()}, {"springs", nlohmann::json::array()}}},
				{"materials2D", nlohmann::json::array()}};
			std::ofstream out(path);
			out << cj.dump(2);
		};
		writeClusterFile(clusterV1, false);
		writeClusterFile(clusterV2, true);

		// Write a sub-file with Solid background to verify loadWeirdFile() does not overwrite scene background
		{
			nlohmann::json sj = {{"version", 2},
								 {"entities", nlohmann::json::array()},
								 {"names", nlohmann::json::array()},
								 {"background", {{"type", static_cast<int>(BackgroundType::Solid)}}}};
			std::ofstream out(subFile);
			out << sj.dump(2);
		}

		manager.loadScene(sceneName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			auto& svc = *scene.services;

			// 1. loadWeirdFile() must not overwrite scene background
			svc.render().getBackground().type = BackgroundType::Sky;
			svc.serialization().loadWeirdFile(subFile.string(), false, false);
			require(svc.render().getBackground().type == BackgroundType::Sky,
					"loadWeirdFile() (outNames != nullptr) must not overwrite active scene background.");

			// 2. Shape::order preservation across reloadInstance() (both same-count and growing cluster)
			const Entity bgShapeEnt = reg.createEntity();
			auto& bgShape = reg.addComponent<Shape>(bgShapeEnt);
			bgShape.distanceFieldId = DefaultShapes::Circle;
			bgShape.layer = 0;
			bgShape.order = 0;

			ClusterInstance& c1 = svc.clusters().instantiate(clusterV1.string(), vec2(10.0f, 5.0f), 0.0f, "rig");
			const uint32_t c1Id = c1.id;
			const Entity c1Box = c1.getEntity("box");
			require(reg.getComponent<Shape>(c1Box).order == 1, "Cluster shape must start at order 1 above bgShape.");

			const Entity fgCutoutEnt = reg.createEntity();
			auto& fgCutout = reg.addComponent<Shape>(fgCutoutEnt);
			fgCutout.distanceFieldId = DefaultShapes::Circle;
			fgCutout.combination = CombinationType::Subtraction;
			fgCutout.layer = 0;
			fgCutout.order = 2;

			// Reload v1: order must remain bg=0, c1Box=1, fgCutout=2
			require(svc.clusters().reloadInstance(c1Id, clusterV1.string()), "v1 reload must succeed.");
			require(reg.getComponent<Shape>(bgShapeEnt).order == 0 &&
						reg.getComponent<Shape>(svc.clusters().getById(c1Id)->getEntity("box")).order == 1 &&
						reg.getComponent<Shape>(fgCutoutEnt).order == 2,
					"reloadInstance() must keep cluster shapes in their original order slot below fgCutout.");

			// 3. Removing ShapeParamBindings via scene override must transform newly-unbound shape to world space on
			// reload
			const Entity boxBeforeUnbind = svc.clusters().getById(c1Id)->getEntity("box");
			reg.getComponentManager<ShapeParamBindings>()->removeData(boxBeforeUnbind);
			reg.freeRemovedComponents();
			svc.clusters().markEntityOverride(boxBeforeUnbind, ClusterOverrideFlag::ShapeParamBindings);

			// Reload v2 (adds a 2nd shape on layer 0): fgCutout must shift to 3 while c1 shapes stay [1, 2],
			// and newly-unbound box must be translated from asset (1, 2) by reloadOffset (10, 5) -> (11, 7)
			require(svc.clusters().reloadInstance(c1Id, clusterV2.string()), "v2 reload must succeed.");
			ClusterInstance* r2 = svc.clusters().getById(c1Id);
			const Entity r2Box = r2->getEntity("box");
			const Entity r2Extra = r2->getEntity("extraCircle");
			require(reg.getComponent<Shape>(bgShapeEnt).order == 0 && reg.getComponent<Shape>(r2Box).order == 1 &&
						reg.getComponent<Shape>(r2Extra).order == 2 && reg.getComponent<Shape>(fgCutoutEnt).order == 3,
					"Growing cluster reload must keep all cluster shapes below later scene shapes (fgCutout).");
			require(!reg.hasComponent<ShapeParamBindings>(r2Box),
					"Overridden ShapeParamBindings removal must persist after reload.");
			const auto& r2BoxShape = reg.getComponent<Shape>(r2Box);
			require(std::abs(r2BoxShape.parameters[0] - 11.0f) < 1e-3f &&
						std::abs(r2BoxShape.parameters[1] - 7.0f) < 1e-3f,
					"Shape unbound via ClusterOverrideFlag::ShapeParamBindings must be transformed to cluster world "
					"space on reload.");

			// 4. destroyCluster() must clear external ShapeParamBindings before IDs can be recycled
			const Entity r2Dot = r2->getEntity("dot");
			const Entity extShapeEnt = reg.createEntity();
			auto& extShape = reg.addComponent<Shape>(extShapeEnt);
			extShape.distanceFieldId = DefaultShapes::Circle;
			extShape.hasCollisions = false;
			extShape.parameters[0] = 0.0f;
			auto& extBind = reg.addComponent<ShapeParamBindings>(extShapeEnt);
			extBind.slots[0] = {r2Dot, INVALID_ENTITY, ShapeParamBindingSource::PosX, 0, 0, 0.0f, 0.0f, 1.0f};
			ShapeBindingSystem::update(reg);
			require(std::abs(extShape.parameters[0] - 10.0f) < 1e-3f,
					"External shape must track cluster dot before destroyCluster().");

			svc.clusters().destroyCluster(c1Id);
			require(!reg.getComponent<ShapeParamBindings>(extShapeEnt).isSlotBound(0),
					"destroyCluster() must clear external ShapeParamBindings referencing destroyed cluster members.");

			// Recycle freed Entity IDs and verify external shape is NOT hijacked
			for (int k = 0; k < 4; ++k)
			{
				Entity recycled = reg.createEntity();
				reg.addComponent<Transform>(recycled).position = vec3(999.0f, 0.0f, 0.0f);
			}
			ShapeBindingSystem::update(reg);
			require(std::abs(reg.getComponent<Shape>(extShapeEnt).parameters[0] - 10.0f) < 1e-3f,
					"Recycled entity IDs after destroyCluster() must not hijack cleared external bindings.");
		}

		// 5. In-memory loadFromJson() with C++ signed int literals for entityA/entityB + immediate binding sync
		manager.loadScene(inMemName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			const int signedDotId = 10;
			const int signedShapeId = 20;
			nlohmann::json inMemJson = {
				{"version", 2},
				{"entities",
				 {{{"id", signedDotId},
				   {"transform",
					{{"position", {7.5f, -3.5f, 0.0f}},
					 {"rotation", {0.0f, 0.0f, 0.0f}},
					 {"scale", {1.0f, 1.0f, 1.0f}}}}},
				  {{"id", signedShapeId},
				   {"shape",
					{{"combination", 0},
					 {"hasCollisions", false},
					 {"layer", 0},
					 {"material", 0},
					 {"order", 0},
					 {"parameters", {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
					 {"smoothFactor", 0.0f},
					 {"type", "Circle"}}},
				   {"shapeParamBindings",
					{{{"param", 0}, {"source", "PosX"}, {"entityA", signedDotId}, {"offset", 0.0f}, {"scale", 1.0f}},
					 {{"param", 1},
					  {"source", "PosY"},
					  {"entityA", signedDotId},
					  {"offset", 0.0f},
					  {"scale", 1.0f}}}}}}}};

			SceneSerializer::loadFromJson(scene, inMemJson, "");
			auto shapeArr = reg.getComponentArray<Shape>();
			require(shapeArr && shapeArr->getSize() == 1, "In-memory loadFromJson must restore shape entity.");
			const Entity loadedShapeEnt = shapeArr->getEntityAtIdx(0);
			require(reg.hasComponent<ShapeParamBindings>(loadedShapeEnt) &&
						reg.getComponent<ShapeParamBindings>(loadedShapeEnt).isSlotBound(0),
					"In-memory loadFromJson must accept signed-integer JSON entityA/entityB values.");
			const auto& loadedShape = reg.getComponent<Shape>(loadedShapeEnt);
			require(std::abs(loadedShape.parameters[0] - 7.5f) < 1e-4f &&
						std::abs(loadedShape.parameters[1] - (-3.5f)) < 1e-4f,
					"Root loadFromJson must immediately evaluate standalone ShapeParamBindings.");
		}

		// 6. Partial entityIdOverrides must not emit duplicate serialized entity IDs on collision
		manager.loadScene(overrideName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			const Entity e1 = reg.createEntity();
			reg.addComponent<Transform>(e1).position = vec3(1.0f, 0.0f, 0.0f);
			const Entity e2 = reg.createEntity();
			reg.addComponent<Transform>(e2).position = vec3(2.0f, 0.0f, 0.0f);

			// Override e1 to e2's raw ID while leaving e2 unmapped
			std::unordered_map<Entity, Entity> partialOverrides = {{e1, e2}};
			const nlohmann::json j = SceneSerializer::serializeToJson(scene, "", &partialOverrides);
			require(j["entities"].size() == 2, "Both entities must serialize.");
			const uint32_t id0 = j["entities"][0]["id"].get<uint32_t>();
			const uint32_t id1 = j["entities"][1]["id"].get<uint32_t>();
			require(id0 != id1, "Partial entityIdOverrides must never emit duplicate serialized entity IDs.");
		}
	}

	void testLight2DSerializationAndRenderSystem()
	{
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);
		WeirdRenderer::Display::width = 800;
		WeirdRenderer::Display::height = 800;

		const std::string srcName = "test-light2d-src";
		const std::string dstName = "test-light2d-dst";
		manager.registerScene<InspectableScene<Scene>>(srcName);
		manager.registerScene<InspectableScene<Scene>>(dstName);
		manager.loadScene(srcName);

		nlohmann::json serialized;
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			auto& l2d = scene.services->render().getLighting2D();
			l2d.ambientColor = vec3(0.2f, 0.3f, 0.4f);
			l2d.ambientIntensity = 0.65f;
			l2d.enableShadows = false;
			l2d.enableFullShadows = true;
			l2d.autoShadowTint = false;
			l2d.shadowTint = vec3(0.5f, 0.6f, 0.9f);

			// Directional light
			Entity dirEnt = reg.createEntity();
			reg.addComponent<Transform>(dirEnt).position = vec3(1.0f, 2.0f, 0.0f);
			auto& dir = reg.addComponent<Light2DComponent>(dirEnt);
			dir.type = Light2DType::Directional;
			dir.color = vec4(1.0f, 0.9f, 0.8f, 1.4f);
			dir.direction = vec2(0.0f, 0.0f); // Should safely normalize to fallback on deserialize / RenderSystem
			dir.castShadows = true;
			scene.services->names().setName(dirEnt, "sun");

			// Point light (inactive intensity = 0 should be skipped by RenderSystem, preserved in JSON)
			Entity offPoint = reg.createEntity();
			reg.addComponent<Transform>(offPoint).position = vec3(3.0f, 4.0f, 0.0f);
			auto& offL = reg.addComponent<Light2DComponent>(offPoint);
			offL.type = Light2DType::Point;
			offL.color = vec4(0.2f, 0.5f, 1.0f, 0.0f);
			offL.radius = 15.0f;
			offL.castShadows = false;
			scene.services->names().setName(offPoint, "off_point");

			// Cone light with penumbra > coneAngle (must clamp cleanly)
			Entity coneEnt = reg.createEntity();
			reg.addComponent<Transform>(coneEnt).position = vec3(-2.0f, 5.0f, 0.0f);
			auto& cone = reg.addComponent<Light2DComponent>(coneEnt);
			cone.type = Light2DType::Cone;
			cone.color = vec4(0.3f, 1.0f, 0.4f, 2.2f);
			cone.direction = vec2(3.0f, -4.0f);
			cone.radius = 22.0f;
			cone.coneAngle = 30.0f;
			cone.conePenumbra = 55.0f;
			cone.coneTilt = 18.0f;
			cone.castShadows = true;
			scene.services->names().setName(coneEnt, "spot");

			serialized = SceneSerializer::serializeToJson(scene);
			require(serialized.contains("lighting2D"), "SceneSerializer must emit lighting2D settings block.");
		}

		manager.loadScene(dstName);
		{
			auto& scene = *static_cast<InspectableScene<Scene>*>(manager.getCurrentScene());
			SceneSerializer::loadFromJson(scene, serialized);
			auto& reg = *scene.registry;
			auto& names = scene.services->names();

			const auto& l2d = scene.services->render().getLighting2D();
			require(std::abs(l2d.ambientColor.r - 0.2f) < 1e-4f && std::abs(l2d.ambientColor.g - 0.3f) < 1e-4f &&
						std::abs(l2d.ambientColor.b - 0.4f) < 1e-4f && std::abs(l2d.ambientIntensity - 0.65f) < 1e-4f,
					"Ambient lighting2D settings must round-trip.");
			require(!l2d.enableShadows && l2d.enableFullShadows && !l2d.autoShadowTint &&
						std::abs(l2d.shadowTint.b - 0.9f) < 1e-4f,
					"Shadow lighting2D settings must round-trip.");

			const Entity sun = names.getEntityByName("sun");
			const Entity off = names.getEntityByName("off_point");
			const Entity spot = names.getEntityByName("spot");
			require(sun != INVALID_ENTITY && off != INVALID_ENTITY && spot != INVALID_ENTITY,
					"All serialized Light2D entities must be restored.");

			const auto& sunL = reg.getComponent<Light2DComponent>(sun);
			require(sunL.type == Light2DType::Directional && std::abs(sunL.color.a - 1.4f) < 1e-4f &&
						std::abs(glm::length(sunL.direction) - 1.0f) < 1e-4f && sunL.castShadows,
					"Directional light must round-trip with safe normalized direction.");

			const auto& offL = reg.getComponent<Light2DComponent>(off);
			require(offL.type == Light2DType::Point && std::abs(offL.color.a) < 1e-4f && !offL.castShadows,
					"Inactive point light must remain preserved in JSON round-trip.");

			const auto& spotL = reg.getComponent<Light2DComponent>(spot);
			require(spotL.type == Light2DType::Cone && std::abs(spotL.coneAngle - 30.0f) < 1e-4f &&
						std::abs(spotL.conePenumbra - 30.0f) < 1e-4f && std::abs(spotL.coneTilt - 18.0f) < 1e-4f &&
						std::abs(spotL.direction.x - 0.6f) < 1e-4f && std::abs(spotL.direction.y - (-0.8f)) < 1e-4f,
					"Cone light must normalize direction, preserve tilt, and clamp penumbra <= coneAngle.");

			// Verify RenderSystem skips inactive light and orders Directional before local lights deterministically
			std::vector<WeirdRenderer::DrawCommand> drawQueue;
			std::vector<WeirdRenderer::Light2D> lights2D;
			std::vector<WeirdRenderer::Light3D> lights3D;
			ResourceManager resMgr;
			RenderSystem::update(reg, resMgr, drawQueue, lights2D, lights3D);
			require(lights2D.size() == 2, "RenderSystem must skip inactive (intensity=0) light.");
			require(lights2D[0].type == 0u && lights2D[1].type == 2u,
					"RenderSystem must sort Directional light ahead of local lights.");
			require(std::abs(lights2D[1].coneAngle - glm::radians(30.0f)) < 1e-4f &&
						std::abs(lights2D[1].conePenumbra - glm::radians(30.0f)) < 1e-4f &&
						std::abs(lights2D[1].coneTilt - glm::radians(18.0f)) < 1e-4f,
					"RenderSystem must convert clamped cone angles to radians.");

			// Add 8 more point lights so total active lights > MAX_LIGHTS_2D and verify directional stays first
			for (int i = 0; i < 8; ++i)
			{
				Entity p = reg.createEntity();
				reg.addComponent<Transform>(p).position = vec3(static_cast<float>(i), 0.0f, 0.0f);
				auto& pl = reg.addComponent<Light2DComponent>(p);
				pl.type = Light2DType::Point;
				pl.color = vec4(1.0f, 1.0f, 1.0f, 1.0f);
				pl.radius = 5.0f;
			}
			RenderSystem::update(reg, resMgr, drawQueue, lights2D, lights3D);
			require(lights2D.size() == 10 && lights2D[0].type == 0u && lights2D[1].type == 2u,
					"RenderSystem must deterministically keep Directional first when >8 active lights exist.");
		}
	}
} // namespace

int main(int argc, char** argv)
{
	return WeirdTests::runTests(
		argc, argv, "WeirdSerializationTests",
		{
			{"ResourceAndShapeAssetPathResolution", testResourceAndShapeAssetPathResolution},
			{"SceneSerializerInMemoryRoundTrip-single", []() { testSceneSerializerInMemoryRoundTrip(false); }},
			{"SceneSerializerInMemoryRoundTrip-threaded", []() { testSceneSerializerInMemoryRoundTrip(true); }},
			{"PlatformerWorldClusterFixedBody-single", []() { testPlatformerWorldClusterFixedBody(false); }},
			{"PlatformerWorldClusterFixedBody-threaded", []() { testPlatformerWorldClusterFixedBody(true); }},
			{"ClusterReloadPreservesSceneOverrides-single", []() { testClusterReloadPreservesSceneOverrides(false); }},
			{"ClusterReloadPreservesSceneOverrides-threaded", []() { testClusterReloadPreservesSceneOverrides(true); }},
			{"ShapeParamBindingsClusterLifecycle-single", []() { testShapeParamBindingsClusterLifecycle(false); }},
			{"ShapeParamBindingsClusterLifecycle-threaded", []() { testShapeParamBindingsClusterLifecycle(true); }},
			{"SceneLoadAutoRefreshesClusters-single", []() { testSceneLoadAutoRefreshesClusters(false); }},
			{"SceneLoadAutoRefreshesClusters-threaded", []() { testSceneLoadAutoRefreshesClusters(true); }},
			{"SceneSerializerBackgroundRoundTrip", testSceneSerializerBackgroundRoundTrip},
			{"ShapeToShapeParamBindingsLifecycle", testShapeToShapeParamBindingsLifecycle},
			{"ClusterStableIdsAndReloadBindingEdgeCases", testClusterStableIdsAndReloadBindingEdgeCases},
			{"ClusterMoveToAndShapeOnlyLifecycle-single", []() { testClusterMoveToAndShapeOnlyLifecycle(false); }},
			{"ClusterMoveToAndShapeOnlyLifecycle-threaded", []() { testClusterMoveToAndShapeOnlyLifecycle(true); }},
			{"ClusterDestroyOrderAndSerializerEdgeCases", testClusterDestroyOrderAndSerializerEdgeCases},
			{"Light2DSerializationAndRenderSystem", testLight2DSerializationAndRenderSystem},
		});
}
