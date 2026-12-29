#pragma once

#include "GlobalSystems.h"
#include <weird-engine.h>

namespace EditorSceneIntegrationNamespace
{
	struct State
	{
		WeirdEngine::Entity activeCheckpoint = WeirdEngine::INVALID_ENTITY;
		WeirdEngine::Entity markerEntity = WeirdEngine::INVALID_ENTITY;
		WeirdEngine::vec2 lastCheckpointPos{0.0f, 0.0f};
		uint32_t playerClusterId = 0;
	};

	static_assert(WeirdEngine::is_snapshot_serializable_v<State>);

	void initCheckpoints(WeirdEngine::Registry& registry, WeirdEngine::ServiceProvider& services);
	void updateCheckpoints(WeirdEngine::Registry& registry, WeirdEngine::ServiceProvider& services);
} // namespace EditorSceneIntegrationNamespace

class EditorSceneIntegration : public WeirdEngine::Scene2D
{
public:
	EditorSceneIntegration()
	{
		addStartSystem(GlobalSystems::enableDebugOptionsSystem);
		addUpdateSystem(GlobalSystems::sceneControlSystem);

		addStartSystem(EditorSceneIntegrationNamespace::initCheckpoints);
		addUpdateSystem(EditorSceneIntegrationNamespace::updateCheckpoints);
	}
};
