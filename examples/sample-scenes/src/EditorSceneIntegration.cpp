#include "EditorSceneIntegration.h"

using namespace WeirdEngine;

namespace EditorSceneIntegrationNamespace
{
	namespace
	{
		constexpr float CHECKPOINT_ACTIVATION_RADIUS = 10.0f;
		constexpr float FALL_OUT_Y = 0.0f;

		void moveCheckpointMarker(Registry& registry, Entity markerEntity, vec2 pos)
		{
			if (markerEntity == INVALID_ENTITY || !registry.isEntityAlive(markerEntity) ||
				!registry.hasComponent<Shape>(markerEntity))
			{
				return;
			}

			auto& shape = registry.getComponent<Shape>(markerEntity);
			shape.parameters[0] = pos.x;
			shape.parameters[1] = pos.y;
			registry.setComponentDirty(shape);
		}

		ClusterInstance* getPlayerCluster(ServiceProvider& services, State& state)
		{
			if (state.playerClusterId != 0)
			{
				if (ClusterInstance* cluster = services.clusters().getById(state.playerClusterId))
				{
					return cluster;
				}
			}

			if (ClusterInstance* cluster = services.clusters().getByName("player"))
			{
				state.playerClusterId = cluster->id;
				return cluster;
			}

			return nullptr;
		}
	} // namespace

	void initCheckpoints(Registry& registry, ServiceProvider& services)
	{
		auto& state = registry.emplaceState<State>();
		state.markerEntity = services.names().getEntityByName("checkpoint_marker");

		ClusterInstance* player = getPlayerCluster(services, state);
		Entity startCheckpoint = services.names().getEntityByName("start");
		if (startCheckpoint == INVALID_ENTITY || !registry.isEntityAlive(startCheckpoint) ||
			!registry.hasComponent<Transform>(startCheckpoint))
		{
			startCheckpoint = INVALID_ENTITY;
			const auto& checkpoints = services.tags().getEntitiesWithTag("dummy");
			for (Entity checkpoint : checkpoints)
			{
				if (registry.isEntityAlive(checkpoint) && registry.hasComponent<Transform>(checkpoint))
				{
					startCheckpoint = checkpoint;
					break;
				}
			}
		}

		if (startCheckpoint != INVALID_ENTITY)
		{
			state.activeCheckpoint = startCheckpoint;
			state.lastCheckpointPos = vec2(registry.getComponent<Transform>(startCheckpoint).position);
			moveCheckpointMarker(registry, state.markerEntity, state.lastCheckpointPos);

			if (player)
			{
				services.clusters().moveTo(*player, state.lastCheckpointPos, true);
			}
		}
	}

	void updateCheckpoints(Registry& registry, ServiceProvider& services)
	{
		State* state = registry.getState<State>();
		if (!state)
		{
			return;
		}

		ClusterInstance* player = getPlayerCluster(services, *state);
		if (!player)
		{
			return;
		}

		const vec2 playerPos = services.clusters().computeCentroid(*player);
		if (playerPos.y < FALL_OUT_Y && state->activeCheckpoint != INVALID_ENTITY)
		{
			if (registry.isEntityAlive(state->activeCheckpoint) &&
				registry.hasComponent<Transform>(state->activeCheckpoint))
			{
				state->lastCheckpointPos = vec2(registry.getComponent<Transform>(state->activeCheckpoint).position);
			}
			services.clusters().moveTo(*player, state->lastCheckpointPos, true);
			moveCheckpointMarker(registry, state->markerEntity, state->lastCheckpointPos);
			Logger::log("[EditorSceneIntegration] Respawned player at checkpoint '" +
						services.names().getName(state->activeCheckpoint) + "'");
			return;
		}

		const float radiusSq = CHECKPOINT_ACTIVATION_RADIUS * CHECKPOINT_ACTIVATION_RADIUS;
		const auto& checkpoints = services.tags().getEntitiesWithTag("dummy");
		for (Entity checkpoint : checkpoints)
		{
			if (checkpoint == state->activeCheckpoint || !registry.isEntityAlive(checkpoint) ||
				!registry.hasComponent<Transform>(checkpoint))
			{
				continue;
			}

			const vec2 checkpointPos = vec2(registry.getComponent<Transform>(checkpoint).position);
			const vec2 diff = playerPos - checkpointPos;
			if (glm::dot(diff, diff) <= radiusSq)
			{
				state->activeCheckpoint = checkpoint;
				state->lastCheckpointPos = checkpointPos;
				moveCheckpointMarker(registry, state->markerEntity, checkpointPos);
				Logger::log("[EditorSceneIntegration] Activated checkpoint '" + services.names().getName(checkpoint) +
							"'");
				break;
			}
		}
	}
} // namespace EditorSceneIntegrationNamespace
