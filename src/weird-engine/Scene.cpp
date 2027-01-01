#include "weird-engine/Scene.h"
#include "weird-audio/AudioEngine.h"
#include "weird-engine/SceneManager.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>

#ifndef WEIRD_DISABLE_IMGUI
#include "weird-renderer/core/WeirdFBDevEGL.h"
#include <glad/glad.h>
#include <imgui.h>
#include <SDL3/SDL.h>
#endif

#include "weird-engine/Assert.h"
#include "weird-engine/components/FlyMovement.h"
#include "weird-engine/components/FlyMovement2D.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/Input.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/math/Default3DSDFs.h"
#include "weird-engine/Profiler.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-physics/components/DistanceConstraintManager.h"
#include "weird-physics/components/RigidBodyManager.h"
#include "weird-physics/components/ShapeManager.h"
#include "weird-physics/components/SpringManager.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/components/SDFRenderer.h"
#include "weird-renderer/components/Shape.h"
#include "weird-renderer/components/TextRenderer.h"

#include "weird-engine/systems/ButtonSystem.h"
#include "weird-engine/systems/CameraSystem.h"
#include "weird-engine/systems/PhysicsInteractionSystem.h"
#include "weird-engine/systems/PhysicsSystem2D.h"
#include "weird-engine/systems/PlayerMovementSystem.h"
#include "weird-engine/systems/RenderSystem.h"
#include "weird-engine/systems/SDFRenderSystem.h"
#include "weird-engine/systems/SDFShaderGenerationSystem.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-engine/systems/ShapeBindingSystem.h"

namespace WeirdEngine
{
	using BuiltinSDFArray = std::array<std::shared_ptr<IMathExpression>, DefaultShapes3D::TOTAL_BUILTIN_SHAPES>;

	static BuiltinSDFArray& getBuiltinSDFsInternal()
	{
		static BuiltinSDFArray s_builtinSdfs{};
		return s_builtinSdfs;
	}

	static bool s_defaultSDFsLocked = false;
	static std::atomic<uint64_t> s_sceneInstanceCounter{0};

	void Scene::registerBuiltinSDFs()
	{
		static bool s_builtinRegistered = false;
		if (s_builtinRegistered)
		{
			return;
		}

		auto& sdfs = getBuiltinSDFsInternal();

		// 2D Default Shapes
		{
			using namespace SDF;
			using namespace DefaultShapes;
#define WEIRD_REGISTER_SHAPE_2D(Name, params, expr) sdfs[Name] = (expr).node;
			WEIRD_BUILTIN_SHAPES_2D(WEIRD_REGISTER_SHAPE_2D)
#undef WEIRD_REGISTER_SHAPE_2D
		}

		// 3D Default Shapes
		{
			using namespace SDF;
			using namespace DefaultShapes3D;
#define WEIRD_REGISTER_SHAPE_3D(Name, params, expr) sdfs[Name] = (expr).node;
			WEIRD_BUILTIN_SHAPES_3D(WEIRD_REGISTER_SHAPE_3D)
#undef WEIRD_REGISTER_SHAPE_3D
		}

		s_builtinRegistered = true;
		s_defaultSDFsLocked = true;
	}

	std::span<const std::shared_ptr<IMathExpression>> Scene::getBuiltinSDFs()
	{
		return getBuiltinSDFsInternal();
	}

	ShapeId Scene::registerDefaultSDF(const Expr& sdf)
	{
		return registerDefaultSDF(sdf.node);
	}

	ShapeId Scene::registerDefaultSDF(std::shared_ptr<IMathExpression> /*sdf*/)
	{
		WEIRD_ASSERT(
			!s_defaultSDFsLocked,
			"Scene::registerDefaultSDF is locked! Custom shapes must be registered via ShapeService::registerSDF.");
		return 0;
	}

	Scene::Scene()
		: m_simulation2D(MAX_ENTITIES, SceneManager::getInstance().getPhysicsSettings())
		, m_runSimulationInThread(SceneManager::getInstance().getPhysicsSettings().runSimulationInThread)
		, m_sceneInstanceId(++s_sceneInstanceCounter)
		, m_resetCameraReprojection(true)
		, m_services(*this)
	{
		// Default 2D material (slot 0)
		m_materials2D[0].id = 0;
		m_materials2D[0].name = "default";
		m_materials2D[0].color = ColorPalette::LightGray;
		m_materials2D[0].secondaryColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
		m_materials2D[0].pattern = Pattern2D::None;
		m_materials2D[0].patternScale = 1.0f;
		m_materials2D[0].emission = 0.0f;
		m_materials2D[0].subsurface = 0.5f;
		m_materials2D[0].roughness = 0.12f;
		m_material2DNameToId["default"] = 0;

		for (size_t i = 1; i < 16; ++i)
		{
			m_materials2D[i].id = static_cast<uint16_t>(i);
			m_materials2D[i].name = "";
			m_materials2D[i].color = vec4(1.0f);
			m_materials2D[i].secondaryColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
			m_materials2D[i].pattern = Pattern2D::None;
			m_materials2D[i].patternScale = 1.0f;
			m_materials2D[i].emission = 0.0f;
			m_materials2D[i].subsurface = 0.5f;
			m_materials2D[i].roughness = 0.12f;
		}

		// Default 3D material (slot 0)
		m_materials3D[0].id = 0;
		m_materials3D[0].name = "default";
		m_materials3D[0].color = ColorPalette::LightGray;
		m_materials3D[0].secondaryColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
		m_materials3D[0].metallic = 0.0f;
		m_materials3D[0].roughness = 1.0f;
		m_materials3D[0].pattern = MaterialPattern::None;
		m_materials3D[0].patternScale = 1.0f;
		m_materials3D[0].emission = 0.0f;
		m_material3DNameToId["default"] = 0;

		for (size_t i = 1; i < 16; ++i)
		{
			m_materials3D[i].id = static_cast<uint16_t>(i);
			m_materials3D[i].name = "";
			m_materials3D[i].color = vec4(1.0f);
			m_materials3D[i].secondaryColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
			m_materials3D[i].metallic = 0.0f;
			m_materials3D[i].roughness = 1.0f;
			m_materials3D[i].pattern = MaterialPattern::None;
			m_materials3D[i].patternScale = 1.0f;
			m_materials3D[i].emission = 0.0f;
		}

		m_material2DCount = 1;
		m_material3DCount = 1;
	}

	Scene::Scene(RenderMode mode)
		: Scene()
	{
		m_renderMode = mode;
	}

	Scene::~Scene()
	{
		m_simulation2D.stopSimulationThread();

#ifndef WEIRD_DISABLE_IMGUI
		if (m_songShapePreview.textureId != 0 && glDeleteTextures != nullptr &&
			(SDL_GL_GetCurrentContext() != nullptr || WeirdRenderer::IsFBDevEGLActive()))
		{
			GLuint tex = static_cast<GLuint>(m_songShapePreview.textureId);
			glDeleteTextures(1, &tex);
			m_songShapePreview.textureId = 0;
		}
#endif

		// TODO: Free resources from all entities
		m_resourceManager.freeResources(0);
	}

	void Scene::start()
	{
		// Custom component managers
		std::shared_ptr<RigidBodyManager> rbManager = std::make_shared<RigidBodyManager>(m_simulation2D);
		m_registry.registerComponent<RigidBody2D>(rbManager);

		if (m_renderMode == RenderMode::RayMarching2D)
		{
			std::shared_ptr<ShapeManager> shapeManager =
				std::make_shared<ShapeManager>(m_simulation2D, m_2DWorldRenderContext);
			m_registry.registerComponent<Shape>(shapeManager);
		}
		else
		{
			std::shared_ptr<ShapeManager> shapeManager =
				std::make_shared<ShapeManager>(m_simulation2D, m_3DWorldRenderContext);
			m_registry.registerComponent<Shape>(shapeManager);
		}

		std::shared_ptr<DistanceConstraintManager> distManager =
			std::make_shared<DistanceConstraintManager>(m_simulation2D, m_registry);
		m_registry.registerComponent<DistanceConstraint>(distManager);

		std::shared_ptr<SpringManager> springManager = std::make_shared<SpringManager>(m_simulation2D, m_registry);
		m_registry.registerComponent<Spring>(springManager);

		std::shared_ptr<UIShapeManager> uiShapeManager = std::make_shared<UIShapeManager>(m_UIRenderContext);
		m_registry.registerComponent<UIShape>(uiShapeManager);

		// Shapes
		registerBuiltinSDFs();
		auto builtins = Scene::getBuiltinSDFs();
		m_sdfs.assign(builtins.begin(), builtins.end());
		m_sdfBounds.assign(builtins.size(), nullptr);
		m_simulation2D.setSDFs(m_sdfs);

		// Initialize simulation
		PhysicsSystem2D::init(m_registry, m_simulation2D);

		// Start simulation if different thread
		if (m_runSimulationInThread)
		{
			m_simulation2D.startSimulationThread();
		}

		m_simulation2D.setStepCallback(&handlePhysicsStep, this);
		m_simulation2D.setCollisionCallback(&handleCollision, this);
		m_simulation2D.setShapeCollisionCallback(&handleShapeCollision, this);

		// Initialize 2D world render context
		m_2DWorldRenderContext.dotRadious = 0.5f;
		m_2DWorldRenderContext.charSpacing = 1.0f;

		// Pre-register built-in components so they are always known for snapshots
		m_registry.registerComponent<Transform>();
		m_registry.registerComponent<ShapeParamBindings>();
		m_registry.registerComponent<ECS::Camera>();
		m_registry.registerComponent<Dot>();
		m_registry.registerComponent<UIDot>();
		m_registry.registerComponent<TextRenderer>();
		m_registry.registerComponent<UITextRenderer>();
		m_registry.registerComponent<ShapeButton>();
		m_registry.registerComponent<ShapeToggle>();
		m_registry.registerComponent<TextButton>();
		m_registry.registerComponent<TextToggle>();
		m_registry.registerComponent<FlyMovement>();
		m_registry.registerComponent<FlyMovement2D>();
		m_registry.registerComponent<Light2DComponent>();

		// Create camera
		m_mainCamera = m_registry.createEntity();
		m_services.names().setName(m_mainCamera, "mainCamera");
		Transform& t = m_registry.addComponent<Transform>(m_mainCamera);
		t.rotation = vec3(0, 0, -1.0f);
		t.position = vec3(0.0f, 0.0f, 35.0f);
		ECS::Camera& c = m_registry.addComponent<ECS::Camera>(m_mainCamera);

		// If a .weird file path was provided (via setSceneFilePath / registerScene),
		// restore saved scene state before the derived class's onStart() runs.
		if (!m_sceneFilePath.empty())
		{
			SceneSerializer::load(*this, m_sceneFilePath);
		}

		onStart(m_registry, m_services);
		for (auto& sys : m_startSystems)
		{
			sys(m_registry, m_services);
		}

		// Refresh simulation SDFs in case onStart registered custom SDFs
		m_simulation2D.setSDFs(m_sdfs);

		switch (m_renderMode)
		{
			case WeirdEngine::Scene::RenderMode::RayMarching3D:
			{
				FlyMovement& fly = m_registry.addComponent<FlyMovement>(m_mainCamera);
				break;
			}
			case WeirdEngine::Scene::RenderMode::RayMarching2D:
			case WeirdEngine::Scene::RenderMode::RayMarchingBoth:
			{
				FlyMovement2D& fly = m_registry.addComponent<FlyMovement2D>(m_mainCamera);
				fly.targetPosition = m_registry.getComponent<Transform>(m_mainCamera).position;
				break;
			}
			default:
				break;
		}

		if (!m_snapshotFilePath.empty() && std::filesystem::exists(m_snapshotFilePath))
		{
			m_services.serialization().loadSnapshot(m_snapshotFilePath);
		}
		else
		{
			PhysicsSystem2D::update(m_registry, m_simulation2D);
		}
	}

	void Scene::update(double delta, double time)
	{
		PROFILE_SCOPE("Scene Update");

		m_lastDelta = static_cast<float>(delta);

		if (Input::GetKey(Input::LeftCtrl) && Input::GetKeyDown((Input::R)))
		{
			m_2DWorldRenderContext.forceShaderReload = true;
			m_UIRenderContext.forceShaderReload = true;
			forceShaderRefresh();
		}

#if defined(WEIRD_DEBUG)
		// Global quick-save (F5) and quick-load (F9) enabled in Debug and RelWithDebInfo
		if (m_enableSnapshotHotkeys)
		{
			if (m_services.input().getKeyDown(Input::KeyCode::F5))
			{
				std::string snapshotName = !m_snapshotFilePath.empty()
											   ? m_snapshotFilePath
											   : (m_name.empty() ? "quicksave.weirdsnap" : (m_name + ".weirdsnap"));
				if (m_services.serialization().saveSnapshot(snapshotName))
				{
					Logger::log("[Snapshot] Quick-saved snapshot to " + snapshotName + " (F5)");
				}
			}
			if (m_services.input().getKeyDown(Input::KeyCode::F9))
			{
				std::string snapshotName = !m_snapshotFilePath.empty()
											   ? m_snapshotFilePath
											   : (m_name.empty() ? "quicksave.weirdsnap" : (m_name + ".weirdsnap"));
				if (m_services.serialization().loadSnapshot(snapshotName))
				{
					Logger::log("[Snapshot] Quick-loaded snapshot from " + snapshotName + " (F9)");
				}
			}
		}
#endif

		// Update systems
		{
			if (m_debugFly)
			{
				PlayerMovementSystem::update(m_registry, static_cast<float>(delta));
			}

			CameraSystem::update(m_registry);
		}

		ButtonSystem::update(m_registry, m_sdfs, m_UIRenderContext, getTime());

		{
			PROFILE_SCOPE("Physics synchronization");
			m_simulation2D.setAudioVolume(WeirdAudio::AudioEngine::getInstance().getAudioVolume());

			if (m_debugInput)
			{
				PhysicsInteractionSystem::update(m_registry);
			}

			PhysicsSystem2D::update(m_registry, m_simulation2D);

			m_simulation2D.update(delta);
		}

		{
			PROFILE_SCOPE("Collision handling");

			// Process queued collisions
			// Static vectors retain heap capacity across frames, avoiding
			// repeated allocations when thousands of collisions are generated.
			static std::vector<PhysicsCollisionEvent> collisions;
			static std::vector<PhysicsShapeCollisionEvent> shapeCollisions;
			collisions.clear();
			shapeCollisions.clear();
			{
				std::lock_guard<std::mutex> lock(m_collisionQueueMutex);
				std::swap(collisions, m_queuedCollisions);
				std::swap(shapeCollisions, m_queuedShapeCollisions);
			}

			auto rigidBodies = m_registry.getComponentArray<RigidBody2D>();

			// Start a new friction aggregation frame: bump the stamp and reset the
			// touched list (accumulators are validated by stamp, never cleared).
			++m_frictionFrameStamp;
			if (m_frictionFrameStamp == 0)
			{
				for (auto& acc : m_frictionAccumulators)
				{
					acc.stamp = 0;
				}
				m_frictionFrameStamp = 1;
			}
			m_touchedFrictionBodies.clear();

			// Candidate impact collection for the frame: debounce resting jitter per body,
			// and keep only the loudest impacts per frame so bursts of thousands of contacts
			// don't thrash the voice pool or cause audio crackling.
			constexpr size_t MAX_IMPACTS_PER_FRAME = 8;
			constexpr float IMPACT_DEBOUNCE_SECONDS = 0.040f;
			const float simTime = static_cast<float>(m_simulation2D.getSimulationTime());

			struct CandidateImpact
			{
				WeirdAudio::SimpleAudioRequest request;
				float intensity = 0.0f;
			};
			std::array<CandidateImpact, MAX_IMPACTS_PER_FRAME> candidateImpacts;
			size_t candidateImpactCount = 0;

			auto addCandidateImpact = [&](const WeirdAudio::SimpleAudioRequest& req, float intensity)
			{
				if (candidateImpactCount < MAX_IMPACTS_PER_FRAME)
				{
					size_t i = candidateImpactCount++;
					while (i > 0 && candidateImpacts[i - 1].intensity < intensity)
					{
						candidateImpacts[i] = candidateImpacts[i - 1];
						--i;
					}
					candidateImpacts[i] = {req, intensity};
				}
				else if (intensity > candidateImpacts[candidateImpactCount - 1].intensity)
				{
					size_t i = candidateImpactCount - 1;
					while (i > 0 && candidateImpacts[i - 1].intensity < intensity)
					{
						candidateImpacts[i] = candidateImpacts[i - 1];
						--i;
					}
					candidateImpacts[i] = {req, intensity};
				}
			};

			auto canTriggerImpact = [&](SimulationID body) -> bool
			{
				size_t idx = static_cast<size_t>(body);
				if (idx >= m_bodyLastImpactTime.size())
				{
					m_bodyLastImpactTime.resize(idx + 1, -1.0f);
				}
				return (simTime - m_bodyLastImpactTime[idx]) >= IMPACT_DEBOUNCE_SECONDS;
			};

			auto markImpactTriggered = [&](SimulationID body)
			{
				size_t idx = static_cast<size_t>(body);
				if (idx >= m_bodyLastImpactTime.size())
				{
					m_bodyLastImpactTime.resize(idx + 1, -1.0f);
				}
				m_bodyLastImpactTime[idx] = simTime;
			};

			for (auto& ev : collisions)
			{
				EntityCollisionEvent entityEvent{ev, getEntityForSimulationId(ev.bodyA, rigidBodies),
												 getEntityForSimulationId(ev.bodyB, rigidBodies)};
				onEntityCollision(m_registry, m_services, entityEvent);
				for (auto& sys : m_entityCollisionSystems)
				{
					sys(m_registry, m_services, entityEvent);
				}

				float relSpeed = glm::length(ev.relativeVelocity);
				float impactIntensity = std::clamp(relSpeed * 0.08f + ev.impulse * 0.04f, 0.0f, 1.0f);
				if (impactIntensity > 0.1f)
				{
					if (canTriggerImpact(ev.bodyA) || canTriggerImpact(ev.bodyB))
					{
						markImpactTriggered(ev.bodyA);
						markImpactTriggered(ev.bodyB);

						WeirdAudio::SimpleAudioRequest req = WeirdAudio::SimpleAudioRequest::makeImpact(
							vec3(ev.position, 0.0f), impactIntensity,
							WeirdAudio::SimpleAudioRequest::ImpactType::BodyBody, m_collisionSoundVolume);

						addCandidateImpact(req, impactIntensity);
					}
				}
			}

			for (auto& ev : shapeCollisions)
			{
				EntityShapeCollisionEvent entityEvent{ev, getEntityForSimulationId(ev.body, rigidBodies)};
				onEntityShapeCollision(m_registry, m_services, entityEvent);
				for (auto& sys : m_entityShapeCollisionSystems)
				{
					sys(m_registry, m_services, entityEvent);
				}

				if (m_enableFrictionSound && ev.state != CollisionState::END)
				{
					// Aggregate per body so each sliding rigidbody becomes one
					// continuous friction source with a stable id, instead of a
					// single global source that jumps around.
					float coef = ev.friction * 0.08f * m_frictionSoundMultiplier;
					if (coef > 0.0f)
					{
						size_t bodyIndex = static_cast<size_t>(ev.body);
						if (bodyIndex >= m_frictionAccumulators.size())
						{
							m_frictionAccumulators.resize(bodyIndex + 1);
						}

						FrictionBodyAccumulator& acc = m_frictionAccumulators[bodyIndex];
						if (acc.stamp != m_frictionFrameStamp)
						{
							acc = FrictionBodyAccumulator{};
							acc.stamp = m_frictionFrameStamp;
							m_touchedFrictionBodies.push_back(ev.body);
						}

						// Level is coef * speed; keep everything squared until the
						// per-body finalize so no square roots are needed per contact.
						acc.maxCoef = std::max(acc.maxCoef, coef);
						acc.speedSq = std::max(acc.speedSq, glm::length2(ev.velocity));
						acc.weightedPosition += vec3(ev.position, 0.0f) * coef;
						acc.weightSum += coef;
					}
				}

				if (ev.state == CollisionState::START)
				{
					float normalSpeed = std::abs(glm::dot(ev.normal, ev.velocity));
					// Play impact audio only if there is an actual impact velocity towards the surface
					if (normalSpeed > 0.25f)
					{
						float penetrationFactor = std::sqrt((std::min)(2.0f * ev.penetration, 1.0f));
						float impactIntensity = std::clamp(normalSpeed * 0.12f + penetrationFactor * 0.3f, 0.0f, 1.0f);

						if (impactIntensity > 0.1f && canTriggerImpact(ev.body))
						{
							markImpactTriggered(ev.body);

							WeirdAudio::SimpleAudioRequest req = WeirdAudio::SimpleAudioRequest::makeImpact(
								vec3(ev.position, 0.0f), impactIntensity,
								WeirdAudio::SimpleAudioRequest::ImpactType::Shape, m_collisionSoundVolume);

							addCandidateImpact(req, impactIntensity);
						}
					}
				}
			}

			// Push the loudest debounced impacts into the audio queue for this frame
			for (size_t i = 0; i < candidateImpactCount; ++i)
			{
				m_audioQueue.push(candidateImpacts[i].request);
			}

			// Finalize per-body sources: one sqrt per contacted body (not per
			// contact), plus a single sqrt for the UI level.
			m_frictionSources.clear();
			float frameMaxLevelSq = 0.0f;
			for (SimulationID body : m_touchedFrictionBodies)
			{
				const FrictionBodyAccumulator& acc = m_frictionAccumulators[static_cast<size_t>(body)];
				if (acc.weightSum <= 0.0f)
					continue;

				const float levelSq = acc.maxCoef * acc.maxCoef * acc.speedSq;
				if (levelSq <= 0.0001f)
					continue;
				frameMaxLevelSq = std::max(frameMaxLevelSq, levelSq);

				WeirdAudio::FrictionSource source;
				source.id = static_cast<uint32_t>(body);
				source.position = acc.weightedPosition / acc.weightSum;
				source.level = std::sqrt(levelSq);
				m_frictionSources.push_back(source);
			}

			// The physics thread steps at a fixed rate and the render loop can run
			// faster, so some frames drain no collision events at all. Hold the last
			// level with a short time-based decay so the debug UI sees a continuous
			// signal instead of 0/value flicker.
			constexpr float FRICTION_HOLD_TAU = 0.08f;
			float holdDecay = std::exp(-static_cast<float>(delta) / FRICTION_HOLD_TAU);
			float frameMaxLevel = frameMaxLevelSq > 0.0f ? std::sqrt(frameMaxLevelSq) : 0.0f;
			m_frictionSoundLevelHold = std::max(frameMaxLevel, m_frictionSoundLevelHold * holdDecay);

			float finalFriction = m_enableFrictionSound
									  ? (m_overrideFrictionSound ? m_manualFrictionLevel : m_frictionSoundLevelHold)
									  : 0.0f;
			m_frictionSoundLevelRead.store(finalFriction, std::memory_order_release);

			m_frictionLevelHistory[m_frictionHistoryHead] = std::clamp(finalFriction, 0.0f, 1.0f);
			m_frictionHistoryHead = (m_frictionHistoryHead + 1) % FRICTION_LEVEL_HISTORY_SIZE;
		}

		{
			PROFILE_SCOPE("OnUpdate");
			onUpdate(m_registry, m_services);
			for (auto& sys : m_updateSystems)
			{
				sys(m_registry, m_services);
			}
			ShapeBindingSystem::update(m_registry);
		}

		{
			PROFILE_SCOPE("Render Queue update");
			RenderSystem::update(m_registry, m_resourceManager, m_drawQueue, m_lights2D, m_lights3D);
		}

		m_registry.freeRemovedComponents();
	}

	float Scene::getTime()
	{
		return static_cast<float>(m_simulation2D.getSimulationTime());
	}

	void Scene::handlePhysicsStep(void* userData)
	{
		Scene* self = static_cast<Scene*>(userData);
		self->onPhysicsStep(self->m_simulation2D);
		for (auto& sys : self->m_physicsStepSystems)
		{
			sys(self->m_simulation2D);
		}
	}

	void Scene::handleCollision(PhysicsCollisionEvent& event, void* userData)
	{
		Scene* self = static_cast<Scene*>(userData);
		self->onPhysicsRigidBodyCollision(self->m_simulation2D, event);
		for (auto& sys : self->m_physicsRigidBodyCollisionSystems)
		{
			sys(self->m_simulation2D, event);
		}

		if (event.ignoreCollision)
			return;

		std::lock_guard<std::mutex> lock(self->m_collisionQueueMutex);
		self->m_queuedCollisions.push_back(event);
	}

	void Scene::handleShapeCollision(PhysicsShapeCollisionEvent& event, void* userData)
	{
		Scene* self = static_cast<Scene*>(userData);
		self->onPhysicsShapeCollision(self->m_simulation2D, event);
		for (auto& sys : self->m_physicsShapeCollisionSystems)
		{
			sys(self->m_simulation2D, event);
		}

		{
			std::lock_guard<std::mutex> lock(self->m_collisionQueueMutex);
			self->m_queuedShapeCollisions.push_back(event);
		}
	}

	// RENDER

	Scene::RenderMode Scene::getRenderMode() const
	{
		return m_renderMode;
	}

	WeirdRenderer::Camera& Scene::getCamera()
	{
		return m_registry.getComponent<Camera>(m_mainCamera).camera;
	}

	void Scene::get2DShapesData(const vec4*& dotData, uint32_t& dotCount, const vec4*& shapeData,
								const Shape2DAABB*& shapeBounds, uint32_t& shapeCount)
	{
		// PROFILE_SCOPE("Fetch World Data");
		SDFRenderSystem::updateDots<Dot, TextRenderer>(m_registry, m_2DWorldRenderContext,
													   m_2DWorldRenderContext.dotBuffer);
		const float audioVol = WeirdAudio::AudioEngine::getInstance().getAudioVolume();
		Shape2D::packShapes<Shape>(m_registry, m_2DWorldRenderContext.shapeBuffer,
								   m_2DWorldRenderContext.shapeOrderScratch, shapeCount,
								   &m_2DWorldRenderContext.shapeBoundsBuffer, &m_sdfBounds, getTime(), audioVol);
		dotCount = static_cast<uint32_t>(m_2DWorldRenderContext.dotBuffer.size());
		dotData = dotCount > 0 ? m_2DWorldRenderContext.dotBuffer.data() : nullptr;
		shapeData = shapeCount > 0 ? m_2DWorldRenderContext.shapeBuffer.data() : nullptr;
		shapeBounds = shapeCount > 0 ? m_2DWorldRenderContext.shapeBoundsBuffer.data() : nullptr;
	}

	void Scene::get3DShapesData(vec4*& data, uint32_t& size, uint32_t& shapeCount)
	{
		// PROFILE_SCOPE("Fetch 3D World Data");
		shapeCount = m_registry.getComponentArray<Shape>()->getSize();
		SDFRenderSystem::update<Dot, Shape, TextRenderer>(m_registry, m_3DWorldRenderContext, data, size);
	}

	void Scene::getUIData(const vec4*& dotData, uint32_t& dotCount, const vec4*& shapeData,
						  const Shape2DAABB*& shapeBounds, uint32_t& shapeCount)
	{
		// PROFILE_SCOPE("Fetch UI Data");
		SDFRenderSystem::updateDots<UIDot, UITextRenderer>(m_registry, m_UIRenderContext, m_UIRenderContext.dotBuffer);
		const float audioVol = WeirdAudio::AudioEngine::getInstance().getAudioVolume();
		Shape2D::packShapes<UIShape>(m_registry, m_UIRenderContext.shapeBuffer, m_UIRenderContext.shapeOrderScratch,
									 shapeCount, &m_UIRenderContext.shapeBoundsBuffer, &m_sdfBounds, getTime(),
									 audioVol);
		dotCount = static_cast<uint32_t>(m_UIRenderContext.dotBuffer.size());
		dotData = dotCount > 0 ? m_UIRenderContext.dotBuffer.data() : nullptr;
		shapeData = shapeCount > 0 ? m_UIRenderContext.shapeBuffer.data() : nullptr;
		shapeBounds = shapeCount > 0 ? m_UIRenderContext.shapeBoundsBuffer.data() : nullptr;
	}

	void Scene::update2DWorldShader(WeirdRenderer::Shader& shader)
	{
		const bool onlyActiveCustom = (m_renderMode != RenderMode::RayMarching2D);
		SDFShaderGenerationSystem::update2D<Shape, SDFRenderSystemContext>(
			m_registry, m_2DWorldRenderContext, shader, m_sdfs, m_sdfDefinitionsVersion,
			static_cast<ShapeId>(DefaultShapes3D::TOTAL_BUILTIN_SHAPES), onlyActiveCustom);
	}

	void Scene::update3DWorldShader(WeirdRenderer::Shader& shader)
	{
		m_simulation2D.setSDFs(m_sdfs);
		SDFShaderGenerationSystem::update<Shape, SDFRenderSystemContext, true>(m_registry, m_3DWorldRenderContext,
																			   shader, m_sdfs);
	}

	void Scene::updateUIShader(WeirdRenderer::Shader& shader)
	{
		const bool onlyActiveCustom = (m_renderMode != RenderMode::RayMarching2D);
		SDFShaderGenerationSystem::update2D<UIShape, SDFRenderSystemContext>(
			m_registry, m_UIRenderContext, shader, m_sdfs, m_sdfDefinitionsVersion,
			static_cast<ShapeId>(DefaultShapes3D::TOTAL_BUILTIN_SHAPES), onlyActiveCustom);
	}

	void Scene::forceShaderRefresh()
	{
		m_2DWorldRenderContext.shapesNeedUpdate = true;
		m_3DWorldRenderContext.shapesNeedUpdate = true;
		m_UIRenderContext.shapesNeedUpdate = true;
	}

	void Scene::mark2DShaderSyncNeeded()
	{
		m_2DWorldRenderContext.compiledSdfVersion = 0;
		m_UIRenderContext.compiledSdfVersion = 0;
	}

	const std::vector<WeirdRenderer::DrawCommand>& Scene::getDrawQueue() const
	{
		return m_drawQueue;
	}

	std::vector<WeirdRenderer::Light2D>& Scene::getLights2D()
	{
		return m_lights2D;
	}

	std::vector<WeirdRenderer::Light3D>& Scene::getLights3D()
	{
		return m_lights3D;
	}

	void Scene::renderExtra(WeirdRenderer::RenderTarget& renderTarget)
	{
		if (m_renderMode == RenderMode::RayMarching3D || m_renderMode == RenderMode::RayMarchingBoth)
		{
			onRender(m_registry, m_services, renderTarget);
			for (auto& sys : m_renderSystems)
			{
				sys(m_registry, m_services, renderTarget);
			}
		}
	}

	// SDFs

	// AUDIO

	AudioRingBuffer<WeirdAudio::SimpleAudioRequest, SOUND_QUEUE_SIZE>& Scene::getAudioQueue()
	{
		return m_audioQueue;
	}

	float Scene::getFrictionSound()
	{
		return m_frictionSoundLevelRead.load(std::memory_order_acquire);
	}

	// Serialization

	Entity Scene::getEntityForSimulationId(SimulationID simulationId,
										   std::shared_ptr<ComponentArray<RigidBody2D>> rigidBodies)
	{
		if (simulationId >= static_cast<SimulationID>(rigidBodies->getSize()))
			return INVALID_ENTITY;

		return rigidBodies->getEntityAtIdx(static_cast<size_t>(simulationId));
	}

	void Scene::loadFromWeirdFile(const std::string& path)
	{
		SceneSerializer::load(*this, path);
	}

	// Utils

	void Scene::renderSettingsTab()
	{
#ifndef WEIRD_DISABLE_IMGUI
		if (ImGui::BeginTabItem("Settings"))
		{

			if (ImGui::CollapsingHeader("Background"))
			{
				ImGui::PushID("Background");
				ImGui::Indent();
				const char* bgTypes[] = {"Solid", "Grid", "Checkers", "Sky", "Custom"};
				int bgTypeIdx = static_cast<int>(m_background.type);
				if (ImGui::Combo("Background Type", &bgTypeIdx, bgTypes, 5))
				{
					m_background.type = static_cast<BackgroundType>(bgTypeIdx);
				}

				if (m_background.type != BackgroundType::Custom)
				{
					ImGui::ColorEdit4("Primary Color", &m_background.primaryColor[0]);
					ImGui::ColorEdit4("Secondary Color", &m_background.secondaryColor[0]);
					ImGui::DragFloat("Scale", &m_background.scale, 0.05f, 0.01f, 100.0f);
					ImGui::DragFloat("Intensity", &m_background.intensity, 0.05f, 0.0f, 10.0f);
					ImGui::SliderFloat("Parallax", &m_background.parallax, 0.0f, 1.0f);
				}

				ImGui::Unindent();
				ImGui::PopID();
			}

			if (ImGui::CollapsingHeader("Lighting 2D"))
			{
				ImGui::PushID("Lighting2D");
				ImGui::Indent();
				ImGui::ColorEdit3("Ambient Color", &m_lighting2D.ambientColor[0]);
				ImGui::DragFloat("Ambient Intensity", &m_lighting2D.ambientIntensity, 0.02f, 0.0f, 5.0f, "%.2f");
				ImGui::Checkbox("Enable Shadows", &m_lighting2D.enableShadows);
				if (!m_lighting2D.enableShadows)
				{
					ImGui::BeginDisabled();
				}
				ImGui::Checkbox("Full Shadows", &m_lighting2D.enableFullShadows);
				if (!m_lighting2D.enableShadows)
				{
					ImGui::EndDisabled();
				}
				ImGui::Checkbox("Auto Shadow Tint", &m_lighting2D.autoShadowTint);
				if (!m_lighting2D.autoShadowTint)
				{
					ImGui::ColorEdit3("Shadow Tint", &m_lighting2D.shadowTint[0]);
				}
				ImGui::Unindent();
				ImGui::PopID();
			}

			if (ImGui::CollapsingHeader("Materials"))
			{
				ImGui::PushID("Materials");
				ImGui::Indent();

				static int selectedMaterial = 0;
				static int matType = 0; // 0 = 2D, 1 = 3D
				static bool showColorWheel = true;

				bool is3D = false;
				if (m_renderMode == RenderMode::RayMarching3D)
				{
					is3D = true;
				}
				else if (m_renderMode == RenderMode::RayMarchingBoth)
				{
					ImGui::RadioButton("2D Materials", &matType, 0);
					ImGui::SameLine();
					ImGui::RadioButton("3D Materials", &matType, 1);
					is3D = (matType == 1);
				}

				selectedMaterial = std::clamp(selectedMaterial, 0, 15);

				// Palette swatches grid
				const float swatchSize = 22.0f;
				const float spacing = ImGui::GetStyle().ItemSpacing.x;
				const float availableWidth = ImGui::GetContentRegionAvail().x;
				const int columns =
					(std::max)(1, static_cast<int>((availableWidth + spacing) / (swatchSize + spacing)));

				for (int i = 0; i < 16; ++i)
				{
					if (i % columns != 0)
					{
						ImGui::SameLine();
					}

					ImGui::PushID(i);
					const bool selected = (selectedMaterial == i);
					const vec4 color = is3D ? m_materials3D[i].color : m_materials2D[i].color;

					if (selected)
					{
						ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.0f);
						ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
					}

					if (ImGui::ColorButton("##mat_swatch", ImVec4(color.r, color.g, color.b, color.a),
										   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
										   ImVec2(swatchSize, swatchSize)))
					{
						selectedMaterial = i;
					}

					if (selected)
					{
						ImGui::PopStyleColor();
						ImGui::PopStyleVar();
					}

					if (ImGui::IsItemHovered())
					{
						const std::string& name = is3D ? m_materials3D[i].name : m_materials2D[i].name;
						if (!name.empty())
						{
							ImGui::SetTooltip("[%d] %s%s", i, name.c_str(), selected ? " (selected)" : "");
						}
						else
						{
							ImGui::SetTooltip("Material %d%s", i, selected ? " (selected)" : "");
						}
					}

					ImGui::PopID();
				}

				ImGui::Spacing();

				// Dropdown selector
				char previewBuf[64];
				const std::string& currentName =
					is3D ? m_materials3D[selectedMaterial].name : m_materials2D[selectedMaterial].name;
				if (!currentName.empty())
				{
					snprintf(previewBuf, sizeof(previewBuf), "[%d] %s", selectedMaterial, currentName.c_str());
				}
				else
				{
					snprintf(previewBuf, sizeof(previewBuf), "Material %d", selectedMaterial);
				}

				if (ImGui::BeginCombo("Select Material", previewBuf))
				{
					for (int i = 0; i < 16; ++i)
					{
						ImGui::PushID(i);
						char itemBuf[64];
						const std::string& name = is3D ? m_materials3D[i].name : m_materials2D[i].name;
						if (!name.empty())
						{
							snprintf(itemBuf, sizeof(itemBuf), "[%d] %s", i, name.c_str());
						}
						else
						{
							snprintf(itemBuf, sizeof(itemBuf), "Material %d", i);
						}

						const bool isSelected = (selectedMaterial == i);
						if (ImGui::Selectable(itemBuf, isSelected))
						{
							selectedMaterial = i;
						}
						if (isSelected)
						{
							ImGui::SetItemDefaultFocus();
						}
						ImGui::PopID();
					}
					ImGui::EndCombo();
				}

				ImGui::Separator();

				// Material properties
				auto renderCommonHeader = [&](auto& mat, const char* pickerId)
				{
					if (!mat.name.empty())
					{
						ImGui::TextDisabled("Slot %d: %s", selectedMaterial, mat.name.c_str());
					}

					ImGui::ColorEdit4("Primary Color", &mat.color[0], ImGuiColorEditFlags_AlphaBar);
					ImGui::SameLine();
					ImGui::Checkbox("Picker Wheel", &showColorWheel);
					if (showColorWheel)
					{
						ImGui::ColorPicker4(pickerId, &mat.color[0], ImGuiColorEditFlags_AlphaBar);
					}
				};

				auto renderPatternControls = [](auto& mat, const char* const* patternNames, int patternCount)
				{
					using PatternEnum = std::decay_t<decltype(mat.pattern)>;
					int currentPattern = std::clamp(static_cast<int>(mat.pattern), 0, patternCount - 1);
					if (ImGui::Combo("Pattern", &currentPattern, patternNames, patternCount))
					{
						mat.pattern = static_cast<PatternEnum>(currentPattern);
					}

					if (currentPattern != 0)
					{
						ImGui::ColorEdit4("Secondary Color", &mat.secondaryColor[0], ImGuiColorEditFlags_AlphaBar);
						ImGui::DragFloat("Pattern Scale", &mat.patternScale, 0.05f, 0.01f, 100.0f);
					}
				};

				if (is3D)
				{
					auto& mat = m_materials3D[selectedMaterial];
					renderCommonHeader(mat, "##Picker3D");

					ImGui::SliderFloat("Metallic", &mat.metallic, 0.0f, 1.0f);
					ImGui::SliderFloat("Roughness", &mat.roughness, 0.0f, 1.0f);

					static constexpr const char* pattern3DNames[] = {"None", "Checkers", "Perlin Noise", "Waves",
																	 "Custom"};
					renderPatternControls(mat, pattern3DNames, static_cast<int>(std::size(pattern3DNames)));

					ImGui::DragFloat("Emission", &mat.emission, 0.05f, 0.0f, 10.0f);
				}
				else
				{
					auto& mat = m_materials2D[selectedMaterial];
					renderCommonHeader(mat, "##Picker2D");

					static constexpr const char* pattern2DNames[] = {"None",	 "Checkers", "Perlin Noise", "Waves",
																	 "Gradient", "Top Edge", "Custom"};
					renderPatternControls(mat, pattern2DNames, static_cast<int>(std::size(pattern2DNames)));

					ImGui::DragFloat("Emission", &mat.emission, 0.05f, 0.0f, 20.0f);
					ImGui::SliderFloat("Subsurface", &mat.subsurface, 0.0f, 2.0f);
					ImGui::SliderFloat("Roughness", &mat.roughness, 0.0f, 1.0f);
				}

				ImGui::Unindent();
				ImGui::PopID();
			}

			ImGui::Separator();
			onImGuiRender(m_registry, m_services);
			for (auto& sys : m_imguiSystems)
			{
				sys(m_registry, m_services);
			}
			ImGui::EndTabItem();
		}
#endif
	}

	void Scene::renderPhysicsTab()
	{
#ifndef WEIRD_DISABLE_IMGUI
		if (ImGui::BeginTabItem("Physics"))
		{

			if (ImGui::Checkbox("Pause simulation", &m_simulationIsPaused))
			{
				if (m_simulationIsPaused)
					m_simulation2D.pause();
				else
					m_simulation2D.resume();
			}

			ImGui::Separator();

			float gravity = m_simulation2D.getGravity();
			if (ImGui::DragFloat("Gravity", &gravity, 0.1f, -100.0f, 100.0f, "%.2f"))
			{
				m_simulation2D.setGravity(gravity);
			}

			float damping = m_simulation2D.getDamping();
			if (ImGui::DragFloat("Damping", &damping, 0.001f, 0.0f, 1.0f, "%.3f"))
			{
				m_simulation2D.setDamping(damping);
			}

			float friction = m_simulation2D.getFriction();
			if (ImGui::DragFloat("Contact friction", &friction, 0.001f, 0.0f, 2.0f, "%.3f"))
			{
				m_simulation2D.setFriction(friction);
			}

			ImGui::Separator();
			ImGui::Checkbox("Show Constraints & Springs", &m_debugDrawConstraints);
			if (m_debugDrawConstraints)
			{
				auto distArray = m_registry.getComponentArray<DistanceConstraint>();
				auto springArray = m_registry.getComponentArray<Spring>();
				size_t distCount = distArray ? distArray->getSize() : 0;
				size_t springCount = springArray ? springArray->getSize() : 0;

				ImGui::Indent();
				ImGui::TextColored(ImVec4(0.0f, 0.86f, 1.0f, 1.0f), "Distance Constraints: %zu (Cyan)", distCount);
				ImGui::TextColored(ImVec4(1.0f, 0.67f, 0.0f, 1.0f), "Springs: %zu (Orange)", springCount);
				ImGui::Unindent();
			}

			ImGui::EndTabItem();
		}
#endif
	}

	void Scene::renderAudioTab()
	{
#ifndef WEIRD_DISABLE_IMGUI
		if (ImGui::BeginTabItem("Audio"))
		{

			auto& audioEngine = WeirdAudio::AudioEngine::getInstance();
			auto& musicEngine = audioEngine.getMusicEngine();
			auto& physicsAudio = audioEngine.getPhysicsEngine();

			// Master Audio Controls
			bool muted = audioEngine.isMuted();
			if (ImGui::Checkbox("Mute All Audio", &muted))
			{
				if (muted)
					audioEngine.mute();
				else
					audioEngine.unmute();
			}

			float masterVol = audioEngine.getMasterVolume();
			if (ImGui::SliderFloat("Master Volume", &masterVol, 0.0f, 1.0f, "%.2f"))
			{
				audioEngine.setMasterVolume(masterVol);
			}

			// Audio Waveform Visualizer
			const auto& audioData = audioEngine.getAudioData();

			ImGui::Text("Waveform (RMS: %.2f)", audioData.currentVolume);
			ImGui::SameLine();
			if (ImGui::Checkbox("Auto-Scale", &m_waveformAutoScale))
			{
				if (m_waveformAutoScale)
					m_waveformAutoScaleRange = 0.05f;
			}

			if (m_waveformAutoScale)
			{
				ImGui::SameLine();
				if (ImGui::SmallButton("Reset"))
				{
					m_waveformAutoScaleRange = 0.05f;
				}

				if (!audioData.waveform.empty() && audioData.currentVolume > 0.0001f)
				{
					float peak = 0.0f;
					for (float s : audioData.waveform)
					{
						peak = (std::max)(peak, std::abs(s));
					}
					// Grows fast to accommodate peaks, but does not shrink
					if (peak > m_waveformAutoScaleRange)
					{
						m_waveformAutoScaleRange = (std::min)(peak * 1.15f, 1.0f);
					}
				}
			}
			else
			{
				ImGui::SameLine();
				ImGui::SetNextItemWidth(100.0f);
				ImGui::SliderFloat("Scale", &m_waveformManualScale, 0.1f, 4.0f, "%.1fx");
			}

			float yRange = 1.0f;
			if (m_waveformAutoScale)
			{
				yRange = std::clamp(m_waveformAutoScaleRange, 0.05f, 1.0f);
			}
			else
			{
				yRange = std::clamp(1.0f / (std::max)(m_waveformManualScale, 0.1f), 0.05f, 2.0f);
			}

			ImGui::PushStyleColor(ImGuiCol_PlotLines, ImVec4(0.25f, 0.92f, 1.00f, 1.00f));
			ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.06f, 0.08f, 0.11f, 1.00f));

			if (!audioData.waveform.empty() && audioData.currentVolume > 0.0005f)
			{
				ImGui::PlotLines("##AudioWaveform", audioData.waveform.data(),
								 static_cast<int>(audioData.waveform.size()), 0, nullptr, -yRange, yRange,
								 ImVec2(-1.0f, 85.0f));
			}
			else
			{
				static const float silence[256] = {0.0f};
				ImGui::PlotLines("##AudioWaveform", silence, 256, 0, "No Signal", -1.0f, 1.0f, ImVec2(-1.0f, 85.0f));
			}

			ImGui::PopStyleColor(2);

			// Procedural Music
			if (ImGui::CollapsingHeader("Procedural Music", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Indent();
				bool musicPlaying = musicEngine.isPlaying();
				if (ImGui::Checkbox("Music Enabled", &musicPlaying))
				{
					musicEngine.setPlaying(musicPlaying);
				}

				float musicVol = musicEngine.getVolume();
				if (ImGui::SliderFloat("Music Volume", &musicVol, 0.0f, 1.0f, "%.2f"))
				{
					musicEngine.setVolume(musicVol);
				}

				auto currentSong = musicEngine.getCurrentSong();
				if (currentSong)
				{
					ImGui::Text("Active Song: %s", currentSong->getName().c_str());
					ImGui::SameLine();
					if (ImGui::SmallButton("Resample Shape"))
					{
						m_services.audio().resampleShape();
					}
					ImGui::SameLine();
					if (ImGui::SmallButton("Recalculate from Shape"))
					{
						musicEngine.setShapeParamsOverridden(false);
						currentSong->calculateMusicalPropertiesFromShape();
						musicEngine.resetInstrumentRackToShape();
						m_services.audio().resampleShape();
					}

					const bool hasShapeExpr = (currentSong->getRawShapeExpression() != nullptr);
					if (!hasShapeExpr)
					{
						ImGui::BeginDisabled();
					}
					if (ImGui::SmallButton("CPU Render Shape"))
					{
						cpuRenderSongShapePreview(*currentSong, musicEngine);
					}
					if (!hasShapeExpr)
					{
						ImGui::EndDisabled();
					}
					if (m_songShapePreview.hasRender)
					{
						ImGui::SameLine();
						if (ImGui::SmallButton("Clear Render"))
						{
							m_songShapePreview.hasRender = false;
						}
						drawSongShapePreview();
					}

					ImGui::Spacing();
					if (ImGui::TreeNodeEx("Musical Properties & Shape Mapping", ImGuiTreeNodeFlags_DefaultOpen))
					{
						const char* scaleNames[] = {
							"Pentatonic Major (Happy/Open)", "Pentatonic Minor (Cool/Synthwave)",
							"Major (Bright/Do-Re-Mi)",		 "Natural Minor (Sad/Serious)",
							"Dorian (Jazzy/Groovy)",		 "Lydian (Dreamy/Sci-Fi)",
							"Chromatic (All 12 Notes)"};
						int scaleIdx = static_cast<int>(currentSong->getScale());
						if (ImGui::Combo("Scale", &scaleIdx, scaleNames, IM_ARRAYSIZE(scaleNames)))
						{
							currentSong->setScale(static_cast<WeirdAudio::MusicalScale>(scaleIdx));
						}

						float baseTempo = currentSong->getTempo();
						if (ImGui::SliderFloat("Base Tempo", &baseTempo, 40.0f, 180.0f, "%.1f BPM"))
						{
							currentSong->setTempo(baseTempo);
						}
						ImGui::TextDisabled("Effective Dynamic Tempo: %.1f BPM (Motion x%.2f)", musicEngine.getTempo(),
											musicEngine.getTempoFromMotion());

						int rootMidi = currentSong->getRootMidi();
						std::string rootLabel = WeirdAudio::SdfSong::midiToNoteString(rootMidi) + " (MIDI " +
												std::to_string(rootMidi) + ")";
						if (ImGui::SliderInt("Root Key", &rootMidi, 48, 72, rootLabel.c_str()))
						{
							currentSong->setRootMidi(rootMidi);
						}

						ImGui::Spacing();
						bool overrideParams = musicEngine.isShapeParamsOverridden();
						if (ImGui::Checkbox("Manual Override Shape Parameters (Tune by Ear)", &overrideParams))
						{
							musicEngine.setShapeParamsOverridden(overrideParams);
						}

						auto p = musicEngine.getShapeParameters();
						if (!overrideParams)
						{
							ImGui::BeginDisabled();
						}
						bool paramsEdited = false;
						paramsEdited |=
							ImGui::SliderFloat("Tempo Factor (Motion)", &p.tempoFactor, 0.70f, 1.40f, "%.2fx");
						paramsEdited |= ImGui::SliderFloat("Melody Density (Spikiness+Motion)", &p.melodyDensity, 0.0f,
														   1.0f, "%.2f");
						paramsEdited |=
							ImGui::SliderFloat("Harmony Richness (Mass)", &p.harmonyRichness, 0.0f, 1.0f, "%.2f");
						paramsEdited |=
							ImGui::SliderFloat("Bass Weight (Mass+Solid Core)", &p.bassWeight, 0.0f, 1.0f, "%.2f");
						paramsEdited |=
							ImGui::SliderFloat("Percussion Energy (Motion+Spikes)", &p.percEnergy, 0.0f, 1.0f, "%.2f");
						paramsEdited |= ImGui::SliderFloat("Brightness (Spikiness)", &p.brightness, 0.0f, 1.0f, "%.2f");
						paramsEdited |=
							ImGui::SliderFloat("Syncopation (Asymmetry+Hollow)", &p.syncopation, 0.0f, 1.0f, "%.2f");
						paramsEdited |=
							ImGui::SliderFloat("Variation (Spikiness+Hollow)", &p.variation, 0.0f, 1.0f, "%.2f");
						if (paramsEdited && overrideParams)
						{
							musicEngine.setShapeParameters(p);
						}
						if (!overrideParams)
						{
							ImGui::EndDisabled();
						}

						ImGui::Spacing();
						const auto traits = musicEngine.getVisualTraits();
						ImGui::TextColored(ImVec4(0.4f, 0.85f, 0.75f, 1.0f),
										   "Measured Visual Shape Traits (Rotation-Invariant):");
						ImGui::ProgressBar(traits.mass, ImVec2(-1.0f, 0.0f), "1. Size / Mass (Fill & Reach)");
						ImGui::ProgressBar(traits.motion, ImVec2(-1.0f, 0.0f), "2. Motion Speed");
						ImGui::ProgressBar(traits.spikiness, ImVec2(-1.0f, 0.0f), "3. Spikiness / Sharpness");
						ImGui::ProgressBar(std::clamp(0.5f * traits.hollowness + 0.5f * traits.asymmetry, 0.0f, 1.0f),
										   ImVec2(-1.0f, 0.0f), "4. Hollowness & Asymmetry");
						ImGui::TreePop();
					}

					ImGui::Spacing();
					if (ImGui::TreeNodeEx("Instrument Rack & Track Mixer (AST Driven)", ImGuiTreeNodeFlags_DefaultOpen))
					{
						auto rack = musicEngine.getInstrumentRack();
						auto vols = musicEngine.getTrackVolumes();
						bool rackChanged = false;
						bool volsChanged = false;

						ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Assigned Waveforms, Kit & Mix:");
						ImGui::SameLine();
						if (ImGui::SmallButton("Reset Rack to AST"))
						{
							musicEngine.resetInstrumentRackToShape();
							rack = musicEngine.getInstrumentRack();
						}

						auto renderTrackStatusBadge = [&](WeirdAudio::MusicTrack track)
						{
							auto state = musicEngine.getTrackPlayState(track);
							const char* label = "[Playing]";
							ImVec4 color = ImVec4(0.3f, 0.9f, 0.4f, 1.0f);
							switch (state)
							{
								case WeirdAudio::TrackPlayState::Playing:
									label = "[Playing]";
									color = ImVec4(0.3f, 0.9f, 0.4f, 1.0f);
									break;
								case WeirdAudio::TrackPlayState::Paused:
									label = "[Breakdown]";
									color = ImVec4(0.9f, 0.8f, 0.3f, 1.0f);
									break;
								case WeirdAudio::TrackPlayState::Ducked:
									label = "[Ducked]";
									color = ImVec4(0.6f, 0.5f, 0.9f, 1.0f);
									break;
								case WeirdAudio::TrackPlayState::Surged:
									label = "[Surged]";
									color = ImVec4(1.0f, 0.6f, 0.1f, 1.0f);
									break;
								case WeirdAudio::TrackPlayState::Dead:
									label = "[Dead]";
									color = ImVec4(0.85f, 0.25f, 0.25f, 1.0f);
									break;
								case WeirdAudio::TrackPlayState::Muted:
								default:
									label = "[Muted]";
									color = ImVec4(0.5f, 0.5f, 0.5f, 1.0f);
									break;
							}
							float badgeColWidth = ImGui::CalcTextSize("[Breakdown]").x + 8.0f;
							float startX = ImGui::GetCursorPosX();
							ImGui::TextColored(color, "%s", label);
							ImGui::SameLine(startX + badgeColWidth);
						};

						const char* waveNames[] = {"Soft Sine (Warm)", "Bandlimited Saw (Bright)",
												   "Pulse Square (Reedy)", "FM Pluck (Bell)", "Wavefolder (Buchla)"};
						const char* kitNames[] = {"Deep 808 Electronic", "Acoustic Punch", "Industrial / 909"};

						float trackNameColWidth =
							(std::max)({ImGui::CalcTextSize("Lead:").x, ImGui::CalcTextSize("Bass:").x,
										ImGui::CalcTextSize("Pad:").x, ImGui::CalcTextSize("Drums:").x}) +
							6.0f;

						// Lead Row
						bool leadEnabled = musicEngine.isTrackEnabled(WeirdAudio::MusicTrack::Lead);
						if (ImGui::Checkbox("##lead_toggle", &leadEnabled))
						{
							musicEngine.setTrackEnabled(WeirdAudio::MusicTrack::Lead, leadEnabled);
						}
						ImGui::SameLine();
						float startXLead = ImGui::GetCursorPosX();
						ImGui::Text("Lead:");
						ImGui::SameLine(startXLead + trackNameColWidth);
						renderTrackStatusBadge(WeirdAudio::MusicTrack::Lead);
						ImGui::SetNextItemWidth(165.0f);
						int leadW = static_cast<int>(rack.lead);
						if (ImGui::Combo("##lead_wave", &leadW, waveNames, IM_ARRAYSIZE(waveNames)))
						{
							rack.lead = static_cast<WeirdAudio::WaveType>(leadW);
							rackChanged = true;
						}
						ImGui::SameLine();
						ImGui::SetNextItemWidth(80.0f);
						volsChanged |= ImGui::SliderFloat("Vol##lead_vol", &vols.lead, 0.0f, 1.5f, "%.2f");

						// Lead Style Row
						const char* leadStyleNames[] = {"Auto (From Shape)", "Repeating Hook (Call & Response)",
														"Chord Arpeggio (Synthwave)", "Lyrical Singing (Slow/Ambient)"};
						int leadStyleIdx = static_cast<int>(musicEngine.getLeadStyle());
						ImGui::SetNextItemWidth(235.0f);
						if (ImGui::Combo("Lead Style", &leadStyleIdx, leadStyleNames, IM_ARRAYSIZE(leadStyleNames)))
						{
							musicEngine.setLeadStyle(static_cast<WeirdAudio::LeadStyle>(leadStyleIdx));
						}
						if (musicEngine.getLeadStyle() == WeirdAudio::LeadStyle::Auto)
						{
							ImGui::SameLine();
							ImGui::TextDisabled("-> %s", WeirdAudio::SdfMusicEngine::getLeadStyleName(
															 musicEngine.getEffectiveLeadStyle()));
						}

						// Bass Row
						bool bassEnabled = musicEngine.isTrackEnabled(WeirdAudio::MusicTrack::Bass);
						if (ImGui::Checkbox("##bass_toggle", &bassEnabled))
						{
							musicEngine.setTrackEnabled(WeirdAudio::MusicTrack::Bass, bassEnabled);
						}
						ImGui::SameLine();
						float startXBass = ImGui::GetCursorPosX();
						ImGui::Text("Bass:");
						ImGui::SameLine(startXBass + trackNameColWidth);
						renderTrackStatusBadge(WeirdAudio::MusicTrack::Bass);
						ImGui::SetNextItemWidth(165.0f);
						int bassW = static_cast<int>(rack.bass);
						if (ImGui::Combo("##bass_wave", &bassW, waveNames, IM_ARRAYSIZE(waveNames)))
						{
							rack.bass = static_cast<WeirdAudio::WaveType>(bassW);
							rackChanged = true;
						}
						ImGui::SameLine();
						ImGui::SetNextItemWidth(80.0f);
						volsChanged |= ImGui::SliderFloat("Vol##bass_vol", &vols.bass, 0.0f, 1.5f, "%.2f");

						// Pad Row
						bool padEnabled = musicEngine.isTrackEnabled(WeirdAudio::MusicTrack::Pad);
						if (ImGui::Checkbox("##pad_toggle", &padEnabled))
						{
							musicEngine.setTrackEnabled(WeirdAudio::MusicTrack::Pad, padEnabled);
						}
						ImGui::SameLine();
						float startXPad = ImGui::GetCursorPosX();
						ImGui::Text("Pad:");
						ImGui::SameLine(startXPad + trackNameColWidth);
						renderTrackStatusBadge(WeirdAudio::MusicTrack::Pad);
						ImGui::SetNextItemWidth(165.0f);
						int padW = static_cast<int>(rack.pad);
						if (ImGui::Combo("##pad_wave", &padW, waveNames, IM_ARRAYSIZE(waveNames)))
						{
							rack.pad = static_cast<WeirdAudio::WaveType>(padW);
							rackChanged = true;
						}
						ImGui::SameLine();
						ImGui::SetNextItemWidth(80.0f);
						volsChanged |= ImGui::SliderFloat("Vol##pad_vol", &vols.pad, 0.0f, 1.5f, "%.2f");

						// Drums Row
						bool drumsEnabled = musicEngine.isTrackEnabled(WeirdAudio::MusicTrack::Drums);
						if (ImGui::Checkbox("##drums_toggle", &drumsEnabled))
						{
							musicEngine.setTrackEnabled(WeirdAudio::MusicTrack::Drums, drumsEnabled);
						}
						ImGui::SameLine();
						float startXDrums = ImGui::GetCursorPosX();
						ImGui::Text("Drums:");
						ImGui::SameLine(startXDrums + trackNameColWidth);
						renderTrackStatusBadge(WeirdAudio::MusicTrack::Drums);
						ImGui::SetNextItemWidth(165.0f);
						if (ImGui::Combo("##drum_kit", &rack.drumKit, kitNames, IM_ARRAYSIZE(kitNames)))
						{
							rackChanged = true;
						}
						ImGui::SameLine();
						ImGui::SetNextItemWidth(80.0f);
						volsChanged |= ImGui::SliderFloat("Vol##drums_vol", &vols.drums, 0.0f, 1.5f, "%.2f");

						ImGui::Spacing();
						ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "Synthesis Modulation:");
						rackChanged |= ImGui::SliderFloat("Pulse Width", &rack.pulseWidth, 0.05f, 0.50f, "%.2f");
						rackChanged |= ImGui::SliderFloat("FM Mod Index", &rack.fmModIndex, 0.0f, 8.0f, "%.2f");
						rackChanged |= ImGui::SliderFloat("Fold Drive", &rack.foldDrive, 0.0f, 6.0f, "%.2f");

						if (rackChanged)
						{
							musicEngine.setInstrumentRack(rack);
						}
						if (volsChanged)
						{
							musicEngine.setTrackVolumes(vols);
						}
						ImGui::TreePop();
					}

					ImGui::Spacing();
					if (ImGui::TreeNodeEx("Arrangement & Dynamic Events", ImGuiTreeNodeFlags_DefaultOpen))
					{
						float playheadBeat = musicEngine.getPlayheadBeat();
						int currentStep = static_cast<int>(playheadBeat * 4.0f) % 256;
						int stepInBar = currentStep % 16;
						int barInSong = (currentStep / 16) % 16;
						int phraseInSong = barInSong / 4;
						uint32_t arch = currentSong->getFingerprint().structuralHash % 3;
						const char* phraseNames[3][4] = {
							{"Intro (No Lead)", "Full Hook", "Breakdown (Chords+Lead)", "Full Drop"},
							{"Atmosphere (No Drums/Bass)", "Rhythm Build", "Full Climax", "Breather"},
							{"Intro Groove", "Full Groove", "Minimal (No Pad)", "Full Groove"}};
						ImGui::Text("Section: %s | Bar %d/16 | Step %d/16", phraseNames[arch][phraseInSong],
									barInSong + 1, stepInBar + 1);

						if (ImGui::SmallButton("Surge (+Climax)"))
						{
							m_services.audio().surge(0.6f);
						}
						ImGui::SameLine();
						if (ImGui::SmallButton("Duck (+Stealth/Danger)"))
						{
							m_services.audio().duck(0.6f);
						}
						ImGui::SameLine();
						if (ImGui::SmallButton("Reset Dynamics"))
						{
							m_services.audio().resetDynamicEffects();
						}
						ImGui::TreePop();
					}

					ImGui::Spacing();
					if (ImGui::TreeNode("AST Topology Fingerprint"))
					{
						const auto& fp = currentSong->getFingerprint();
						ImGui::Text("Structural Seed: 0x%08X", fp.structuralHash);
						ImGui::Text("Total Operators: %d", fp.nodeCount);
						ImGui::Text("Tree Depth:      %d", fp.maxDepth);
						ImGui::Text("Branching Nodes: %d", fp.branchCount);
						ImGui::TreePop();
					}
				}
				else
				{
					ImGui::TextDisabled("No active song");
				}
				ImGui::Unindent();
			}

			// Friction & Physics Sound Parameters
			if (ImGui::CollapsingHeader("Friction & Physics Sound", ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::Indent();
				float physVol = physicsAudio.getVolume();
				if (ImGui::SliderFloat("Physics Audio Volume", &physVol, 0.0f, 1.0f, "%.2f"))
				{
					physicsAudio.setVolume(physVol);
				}

				bool spatial = physicsAudio.isSpatialAudioEnabled();
				if (ImGui::Checkbox("Spatial Audio Enabled", &spatial))
				{
					physicsAudio.setSpatialAudioEnabled(spatial);
				}

				bool voicesEnabled = physicsAudio.isVoicesEnabled();
				if (ImGui::Checkbox("Enable Collision Sounds", &voicesEnabled))
				{
					physicsAudio.setVoicesEnabled(voicesEnabled);
				}

				float collisionVolumePercent = m_collisionSoundVolume * 100.0f;
				if (ImGui::SliderFloat("Collision Sound Volume", &collisionVolumePercent, 0.0f, 500.0f, "%.0f%%"))
				{
					m_collisionSoundVolume = collisionVolumePercent / 100.0f;
				}

				ImGui::Checkbox("Enable Friction Sound", &m_enableFrictionSound);
				ImGui::SliderFloat("Friction Multiplier", &m_frictionSoundMultiplier, 0.0f, 5.0f, "%.2fx");

				int maxFrictionVoices = static_cast<int>(physicsAudio.getMaxFrictionVoices());
				if (ImGui::SliderInt("Max Friction Voices", &maxFrictionVoices, 1,
									 static_cast<int>(WeirdAudio::PhysicsAudioEngine::MAX_FRICTION_VOICES)))
				{
					physicsAudio.setMaxFrictionVoices(static_cast<size_t>(maxFrictionVoices));
				}

				float frictionCellSize = physicsAudio.getFrictionCellSize();
				if (ImGui::SliderFloat("Friction Cell Size", &frictionCellSize,
									   WeirdAudio::PhysicsAudioEngine::MIN_FRICTION_CELL_SIZE,
									   WeirdAudio::PhysicsAudioEngine::MAX_FRICTION_CELL_SIZE, "%.1f u"))
				{
					physicsAudio.setFrictionCellSize(frictionCellSize);
				}

				ImGui::Checkbox("Override Friction (Test)", &m_overrideFrictionSound);
				if (m_overrideFrictionSound)
				{
					ImGui::SliderFloat("Manual Friction Level", &m_manualFrictionLevel, 0.0f, 1.0f, "%.2f");
				}

				float liveFriction = m_frictionSoundLevelRead.load(std::memory_order_acquire);
				char frictionOverlay[96];
				std::snprintf(frictionOverlay, sizeof(frictionOverlay), "Live: %.3f | Synthesizer: %.3f", liveFriction,
							  physicsAudio.getFrictionLevel());
				ImGui::PlotLines("##friction_level_history", m_frictionLevelHistory,
								 static_cast<int>(FRICTION_LEVEL_HISTORY_SIZE), static_cast<int>(m_frictionHistoryHead),
								 frictionOverlay, 0.0f, 1.0f, ImVec2(-1.0f, 70.0f));
				ImGui::Text("Active Collision Voices: %zu | Friction: %zu active / %zu releasing | Cells: %zu",
							physicsAudio.getActiveVoiceCount(), physicsAudio.getActiveFrictionVoiceCount(),
							physicsAudio.getReleasingFrictionVoiceCount(), physicsAudio.getOccupiedFrictionCellCount());
				ImGui::Text("Hard Steals (last frame): %zu", physicsAudio.getLastFrictionStealCount());
				ImGui::Unindent();
			}
			ImGui::EndTabItem();
		}
#endif
	}

#ifndef WEIRD_DISABLE_IMGUI
	void Scene::cpuRenderSongShapePreview(const WeirdAudio::SdfSong& song,
										  const WeirdAudio::SdfMusicEngine& musicEngine)
	{
		const auto shape = song.getRawShapeExpression();
		if (!shape)
		{
			m_songShapePreview.hasRender = false;
			return;
		}

		constexpr int kRes = SongShapePreview::RESOLUTION;
		constexpr float kDomainRadius = WeirdAudio::SdfSong::DOMAIN_RADIUS;
		float sampleRadius = song.getSampleRadius();
		if (sampleRadius <= 0.01f)
		{
			sampleRadius = WeirdAudio::SdfSong::SAMPLE_RADIUS;
		}
		const double sceneTime = musicEngine.getSceneTime();

		float evalParams[12]{};
		packSdfParameterPrefix(evalParams, song.getParameters(), static_cast<float>(sceneTime));

		auto evalAt = [&](float px, float py) -> float
		{
			evalParams[9] = px;
			evalParams[10] = py;
			return shape->getValue(evalParams);
		};

		std::vector<uint8_t> pixels(static_cast<size_t>(kRes) * static_cast<size_t>(kRes) * 4u, 255u);
		const float cellSize = (2.0f * kDomainRadius) / static_cast<float>(kRes);
		int insidePixels = 0;

		for (int iy = 0; iy < kRes; ++iy)
		{
			const float py = kDomainRadius - (static_cast<float>(iy) + 0.5f) * cellSize;
			for (int ix = 0; ix < kRes; ++ix)
			{
				const float px = -kDomainRadius + (static_cast<float>(ix) + 0.5f) * cellSize;
				const float d = evalAt(px, py);
				const bool inside = std::isfinite(d) && (d <= 0.0f);
				if (inside)
				{
					++insidePixels;
				}

				const size_t idx = (static_cast<size_t>(iy) * static_cast<size_t>(kRes) + static_cast<size_t>(ix)) * 4u;
				if (inside)
				{
					pixels[idx + 0] = 215u;
					pixels[idx + 1] = 240u;
					pixels[idx + 2] = 250u;
					pixels[idx + 3] = 255u;
				}
				else
				{
					pixels[idx + 0] = 20u;
					pixels[idx + 1] = 24u;
					pixels[idx + 2] = 32u;
					pixels[idx + 3] = 255u;
				}
			}
		}

		const float dCenter = evalAt(0.0f, 0.0f);
		m_songShapePreview.centerInside = std::isfinite(dCenter) && (dCenter <= 0.0f);

		auto evaluateSamples = [&](const auto& offsets, std::vector<SongShapePreviewSample>& out) -> int
		{
			out.clear();
			out.reserve(offsets.size());
			int insideCount = 0;
			for (const glm::vec2& pt : offsets)
			{
				const float d = evalAt(pt.x, pt.y);
				const bool inside = std::isfinite(d) && (d <= 0.0f);
				if (inside)
				{
					++insideCount;
				}
				out.push_back({pt.x, pt.y, inside});
			}
			return insideCount;
		};

		m_songShapePreview.insideDomainSamples =
			evaluateSamples(WeirdAudio::SdfMusicEngine::getDomainSampleOffsets(), m_songShapePreview.domainSamples);
		m_songShapePreview.insideRingSamples = evaluateSamples(
			WeirdAudio::SdfMusicEngine::getRingSampleOffsets(sampleRadius), m_songShapePreview.ringSamples);

		GLuint tex = static_cast<GLuint>(m_songShapePreview.textureId);
		glActiveTexture(GL_TEXTURE0);
		if (tex == 0)
		{
			glGenTextures(1, &tex);
			glBindTexture(GL_TEXTURE_2D, tex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kRes, kRes, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
			m_songShapePreview.textureId = static_cast<uint32_t>(tex);
		}
		else
		{
			glBindTexture(GL_TEXTURE_2D, tex);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kRes, kRes, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
		}
		glBindTexture(GL_TEXTURE_2D, 0);

		m_songShapePreview.songName = song.getName();
		m_songShapePreview.domainRadius = kDomainRadius;
		m_songShapePreview.sampleRadius = sampleRadius;
		m_songShapePreview.sceneTime = sceneTime;
		m_songShapePreview.insidePixelCount = insidePixels;
		m_songShapePreview.hasRender = true;
	}

	void Scene::drawSongShapePreview()
	{
		if (!m_songShapePreview.hasRender || m_songShapePreview.textureId == 0)
		{
			return;
		}

		constexpr int kRes = SongShapePreview::RESOLUTION;
		const float availWidth = ImGui::GetContentRegionAvail().x;
		const float zoom = (availWidth >= static_cast<float>(kRes) * 2.0f) ? 2.0f : 1.0f;
		const float displaySize = static_cast<float>(kRes) * zoom;

		ImGui::Image(ImTextureRef(static_cast<ImTextureID>(m_songShapePreview.textureId)),
					 ImVec2(displaySize, displaySize), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));

		const ImVec2 imgMin = ImGui::GetItemRectMin();
		const ImVec2 imgMax = ImGui::GetItemRectMax();
		const float domainRadius = m_songShapePreview.domainRadius;
		const float invDiameter = (domainRadius > 0.0f) ? (1.0f / (2.0f * domainRadius)) : 0.01f;
		const float pxPerUnit = displaySize * invDiameter;

		auto toImgPos = [&](float sx, float sy) -> ImVec2
		{
			const float u = (sx + domainRadius) * invDiameter;
			const float v = (domainRadius - sy) * invDiameter;
			return ImVec2(imgMin.x + u * displaySize, imgMin.y + v * displaySize);
		};

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRect(imgMin, imgMax, IM_COL32(110, 120, 140, 180));
		drawList->AddLine(toImgPos(-domainRadius, 0.0f), toImgPos(domainRadius, 0.0f), IM_COL32(140, 150, 170, 55));
		drawList->AddLine(toImgPos(0.0f, -domainRadius), toImgPos(0.0f, domainRadius), IM_COL32(140, 150, 170, 55));

		const ImVec2 centerPos = toImgPos(0.0f, 0.0f);
		drawList->AddCircle(centerPos, domainRadius * pxPerUnit, IM_COL32(170, 185, 210, 110), 64, 1.0f);
		drawList->AddCircle(centerPos, m_songShapePreview.sampleRadius * pxPerUnit, IM_COL32(255, 205, 70, 110), 48,
							1.0f);

		const float dotRadius = (zoom > 1.0f) ? 3.0f : 2.0f;
		for (const auto& sample : m_songShapePreview.domainSamples)
		{
			const ImVec2 pos = toImgPos(sample.x, sample.y);
			const ImU32 fill = sample.inside ? IM_COL32(60, 235, 115, 235) : IM_COL32(235, 75, 75, 220);
			drawList->AddCircleFilled(pos, dotRadius, fill);
			drawList->AddCircle(pos, dotRadius, IM_COL32(10, 12, 16, 220));
		}

		auto drawRingMarker = [&](float sx, float sy, bool inside, float halfSize)
		{
			const ImVec2 pos = toImgPos(sx, sy);
			const ImVec2 a(pos.x - halfSize, pos.y - halfSize);
			const ImVec2 b(pos.x + halfSize, pos.y + halfSize);
			const ImU32 fill = inside ? IM_COL32(255, 215, 50, 240) : IM_COL32(90, 165, 255, 220);
			drawList->AddRectFilled(a, b, fill);
			drawList->AddRect(a, b, IM_COL32(10, 12, 16, 220));
		};

		const float ringHalf = (zoom > 1.0f) ? 2.2f : 1.6f;
		for (const auto& sample : m_songShapePreview.ringSamples)
		{
			drawRingMarker(sample.x, sample.y, sample.inside, ringHalf);
		}
		drawRingMarker(0.0f, 0.0f, m_songShapePreview.centerInside, (zoom > 1.0f) ? 3.0f : 2.0f);

		if (availWidth >= displaySize + 190.0f)
		{
			ImGui::SameLine();
		}
		ImGui::BeginGroup();
		const int totalPixels = kRes * kRes;
		const float fillPct =
			100.0f * static_cast<float>(m_songShapePreview.insidePixelCount) / static_cast<float>(totalPixels);
		ImGui::Text("%s (t=%.2fs)", m_songShapePreview.songName.c_str(), m_songShapePreview.sceneTime);
		ImGui::TextDisabled("Grid: %dx%d ([-%.0f, %.0f], 1 u/px)", kRes, kRes, domainRadius, domainRadius);
		ImGui::Text("Inside (d <= 0): %d / %d (%.1f%%)", m_songShapePreview.insidePixelCount, totalPixels, fillPct);
		ImGui::TextColored(ImVec4(0.35f, 0.92f, 0.50f, 1.0f), "Domain (%zu spiral): %d / %zu inside",
						   m_songShapePreview.domainSamples.size(), m_songShapePreview.insideDomainSamples,
						   m_songShapePreview.domainSamples.size());
		ImGui::TextColored(ImVec4(1.00f, 0.84f, 0.25f, 1.0f), "Ring (%zu @ r=%.0f): %d / %zu inside",
						   m_songShapePreview.ringSamples.size(), m_songShapePreview.sampleRadius,
						   m_songShapePreview.insideRingSamples, m_songShapePreview.ringSamples.size());
		ImGui::Text("Center (0, 0): %s", m_songShapePreview.centerInside ? "inside" : "outside");
		ImGui::TextDisabled("Dot=Domain (G=in/R=out), Sq=Ring (Y=in/B=out)");
		ImGui::EndGroup();
	}
#endif

	void Scene::renderHierarchyTab()
	{
#ifndef WEIRD_DISABLE_IMGUI
		if (ImGui::BeginTabItem("Hierarchy"))
		{

			for (Entity e = 0; e < m_registry.getEntityCount(); ++e)
			{
				std::vector<size_t> componentIDs = m_registry.getComponentTypes(e);

				if (componentIDs.empty())
					continue;

				std::string name = m_services.names().getEntityName(e);
				std::string label =
					name.empty() ? ("Entity " + std::to_string(e)) : (name + " (ID: " + std::to_string(e) + ")");

				if (ImGui::TreeNode(label.c_str()))
				{
					ImGui::TextDisabled("Attached Components:");

					for (size_t compID : componentIDs)
					{
						std::string compName = m_registry.getComponentName(compID);
						ImGui::BulletText("%s", compName.c_str());
					}

					ImGui::TreePop();
				}
			}
			ImGui::EndTabItem();
		}
#endif
	}

	void Scene::renderPhysicsStatsUI()
	{
#ifndef WEIRD_DISABLE_IMGUI
		auto simStats = m_simulation2D.getPerformanceStats();
		ImGui::Text("Step:  %.2f ms", simStats.timePerStepMs);
		ImGui::Text("  Broad Phase: %.3f ms", simStats.broadPhaseMs);
		ImGui::Text("  Narrow Phase: %.3f ms", simStats.narrowPhaseMs);
		ImGui::Text("  Shape Eval:  %.3f ms", simStats.shapeEvaluationMs);
		ImGui::Text("  Collisions:  %.3f ms", simStats.collisionEventsMs);
		ImGui::Text("  Integration: %.3f ms", simStats.integrationMs);
		ImGui::Text("Sim/Real Time: %.2fx", simStats.simulationRatio);
#endif
	}

	void Scene::renderCustomUI()
	{
#ifndef WEIRD_DISABLE_IMGUI
		renderConstraintsDebug();
		onCustomUI(m_registry, m_services);
		for (auto& sys : m_customUISystems)
		{
			sys(m_registry, m_services);
		}
#endif
	}

	void Scene::renderConstraintsDebug()
	{
#ifndef WEIRD_DISABLE_IMGUI
		if (!m_debugDrawConstraints)
		{
			return;
		}

		if (m_mainCamera == INVALID_ENTITY || !m_registry.hasComponent<Transform>(m_mainCamera))
		{
			return;
		}

		const auto& cameraTransform = m_registry.getComponent<Transform>(m_mainCamera);
		if (cameraTransform.position.z == 0.0f)
		{
			return;
		}

		const float winH = static_cast<float>((std::max)(1, WeirdRenderer::Display::height));
		auto toImGui = [&](vec2 world) -> ImVec2
		{
			const vec2 screen = ECS::Camera::worldPosition2DToScreenPosition(cameraTransform, world);
			return ImVec2(screen.x, winH - screen.y);
		};

		ImDrawList* drawList = ImGui::GetBackgroundDrawList();
		const ImU32 distColor = IM_COL32(0, 220, 255, 220);
		const ImU32 springColor = IM_COL32(255, 170, 0, 220);

		auto distArray = m_registry.getComponentArray<DistanceConstraint>();
		if (distArray && distArray->getSize() > 0)
		{
			m_registry.forEach<DistanceConstraint>(
				[&](Entity entity, DistanceConstraint& constraint)
				{
					if (constraint.entityA != INVALID_ENTITY && constraint.entityB != INVALID_ENTITY &&
						m_registry.hasComponent<Transform>(constraint.entityA) &&
						m_registry.hasComponent<Transform>(constraint.entityB))
					{
						const auto& tA = m_registry.getComponent<Transform>(constraint.entityA);
						const auto& tB = m_registry.getComponent<Transform>(constraint.entityB);
						ImVec2 pA = toImGui(vec2(tA.position.x, tA.position.y));
						ImVec2 pB = toImGui(vec2(tB.position.x, tB.position.y));
						drawList->AddLine(pA, pB, distColor, 2.0f);
					}
				});
		}

		auto springArray = m_registry.getComponentArray<Spring>();
		if (springArray && springArray->getSize() > 0)
		{
			m_registry.forEach<Spring>(
				[&](Entity entity, Spring& spring)
				{
					if (spring.entityA != INVALID_ENTITY && spring.entityB != INVALID_ENTITY &&
						m_registry.hasComponent<Transform>(spring.entityA) &&
						m_registry.hasComponent<Transform>(spring.entityB))
					{
						const auto& tA = m_registry.getComponent<Transform>(spring.entityA);
						const auto& tB = m_registry.getComponent<Transform>(spring.entityB);
						ImVec2 pA = toImGui(vec2(tA.position.x, tA.position.y));
						ImVec2 pB = toImGui(vec2(tB.position.x, tB.position.y));
						drawList->AddLine(pA, pB, springColor, 2.0f);
					}
				});
		}
#endif
	}
} // namespace WeirdEngine
