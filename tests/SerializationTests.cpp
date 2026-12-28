#include "TestHarness.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-engine/services/ShapeService.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-physics/components/Spring.h"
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
			"D:\\Projects\\weird-engine\\examples\\sample-scenes\\assets\\platformer_player.weirdshape");
		const std::string resolvedWinLegacySubfolder = resources.resolveAssetPath(
			"D:\\Projects\\weird-engine\\examples\\sample-scenes\\assets\\tests\\fann.weirdshape");

		require(std::filesystem::exists(resolvedRel) && resolvedRel == resolvedSibling,
				"Relative shape asset paths must resolve cleanly against asset root and scene directory.");
		require(std::filesystem::exists(resolvedWinLegacy) &&
					std::filesystem::path(resolvedWinLegacy).filename() == "platformer_player.weirdshape",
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
		});
}
