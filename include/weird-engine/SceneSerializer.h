#pragma once

#include <cstdint>
#include <json/json.h>
#include <string>
#include <unordered_map>
#include <vector>

#include "weird-engine/ecs/Entity.h"
#include "weird-engine/services/NameService.h"

namespace WeirdEngine
{
	class Scene;
	struct Light2DComponent;

	class SceneSerializer
	{
	public:
		/// Name map type: entity name → entity id.
		using NameMap = ::WeirdEngine::NameMap;

		static nlohmann::json serializeLight2D(const Light2DComponent& light);
		static void deserializeLight2D(const nlohmann::json& j, Light2DComponent& light);

		// Serialize the full scene state (entities, components, physics constraints,
		// and entity names) into an in-memory JSON object.
		// If entityIdOverrides is non-null, maps runtime Entity IDs to persistent serialized IDs.
		static nlohmann::json serializeToJson(Scene& scene, const std::string& referencePath = "",
											  const std::unordered_map<Entity, Entity>* entityIdOverrides = nullptr);

		// Restore scene state from an in-memory JSON object.
		// When refreshClustersFromAssets is true (and loading a root scene with outNames == nullptr and
		// outEntities == nullptr), each loaded cluster instance is refreshed from its referenced
		// .weirdcluster asset on disk if found; missing assets keep their baked scene entities.
		static void loadFromJson(Scene& scene, const nlohmann::json& j, const std::string& referencePath = "",
								 NameMap* outNames = nullptr, bool restoreCamera = true,
								 std::vector<Entity>* outEntities = nullptr,
								 std::unordered_map<Entity, Entity>* outSourceEntityIds = nullptr,
								 bool refreshClustersFromAssets = false);

		// Serialize the full scene state (entities, components, physics constraints,
		// and entity names) to a .weird file (JSON internally).
		// On failure (e.g. file cannot be opened) an error is printed to stderr and
		// the call returns without throwing.
		static void save(Scene& scene, const std::string& filename,
						 const std::unordered_map<Entity, Entity>* entityIdOverrides = nullptr);

		// Restore scene state from a previously saved .weird file.
		// Called automatically by Scene::start() when a file path has been set via
		// Scene::setSceneFilePath(). On failure an error is printed to stderr and
		// the call returns without throwing.
		// If outNames is non-null, loaded names are stored there (using new entity
		// IDs) instead of being added to the scene's internal name maps.  When
		// outNames is nullptr the names are inserted into the scene as before.
		// If restoreCamera is true, camera state from the file is applied to the main camera.
		// If outEntities is non-null, every newly created Entity ID is appended to it.
		// If outSourceEntityIds is non-null, maps each newly created Entity ID to the
		// serialized "id" stored in the source file.
		// If refreshClustersFromAssets is true (default for root scene loads), each loaded
		// cluster instance is refreshed from its referenced .weirdcluster asset on disk if
		// available; missing assets fall back to the baked entities stored in the scene file.
		static void load(Scene& scene, const std::string& path, NameMap* outNames = nullptr, bool restoreCamera = true,
						 std::vector<Entity>* outEntities = nullptr,
						 std::unordered_map<Entity, Entity>* outSourceEntityIds = nullptr,
						 bool refreshClustersFromAssets = true);
	};
} // namespace WeirdEngine
