#include "weird-physics/Simulation2D.h"

#include <algorithm>
#include <stdexcept>

#include "glm/gtx/norm.hpp"
#include "weird-engine/Assert.h"
#include "weird-engine/Logger.h"
#include "weird-engine/systems/Shape2DPacking.h"

namespace WeirdEngine
{

	namespace
	{
		// True on whatever thread currently runs physics steps. Lets
		// Simulation2D::isPhysicsExecutionContext() and the getPhysics*()
		// assertions work in both threaded and single-threaded simulation.
		thread_local bool g_inPhysicsExecution = false;

		class PhysicsExecutionScope
		{
		public:
			PhysicsExecutionScope()
				: m_previous(g_inPhysicsExecution)
			{
				g_inPhysicsExecution = true;
			}

			~PhysicsExecutionScope()
			{
				g_inPhysicsExecution = m_previous;
			}

		private:
			bool m_previous;
		};
	} // namespace

#define MEASURE_PERFORMANCE false
#define INTEGRATION_METHOD 1

	using namespace std::chrono;

	constexpr size_t MAX_STEPS = 10;
	const float EPSILON = 0.0001f;

	Simulation2D::Simulation2D(size_t size, const PhysicsSettings& settings)
		: m_positions(new vec2[size])
		, m_positionsRead(new vec2[size])
		, m_positionsAux(new vec2[size])
		, m_previousPositions(new vec2[size])
		, m_velocities(new vec2[size])
		, m_velocitiesRead(new vec2[size])
		, m_velocitiesAux(new vec2[size])
		, m_forces(new vec2[size])
		, m_impulsesSinceLastUpdate(false)
		, m_impulses(new vec2[size])
		, m_continuousForcesRead(new vec2[size])
		, m_continuousForcesWrite(new vec2[size])
		, m_mass(new float[size])
		, m_invMass(new float[size])
		, m_userData(new BodyUserData*[size])
		, m_maxSize(size)
		, m_size(0)
		, m_allocated(0)
		, m_substeps(1)
		, m_simulationFrequency(settings.simulationFrequency)
		, m_fixedDeltaTime(1.0 / static_cast<double>(settings.simulationFrequency))
		, m_fixedDeltaTimeF(static_cast<float>(m_fixedDeltaTime))
		, m_relaxationSteps(settings.relaxationSteps)
		, m_gravity(settings.gravity)
		, m_contactFriction(settings.friction)
		, m_push(10.0f * settings.simulationFrequency)
		, m_damping(settings.damping)
		, m_collisionDetectionMethod(MethodNaive)
		, m_useSimdOperations(false)
		, m_diameter(1.0f)
		, m_diameterSquared(m_diameter * m_diameter)
		, m_radious(m_diameter / 2.0f)
		, m_bodyActive(size, 0)
		, m_collisionEnabled(size, 1)
		, m_shapeCollisionEnabled(size, 1)
		, m_bodyType(size, BodyType::Dynamic)
		, m_collisionMap(size)
		, m_head(8191, -1)
	{
		for (size_t i = 0; i < m_maxSize; i++)
		{
			m_positions[i] = vec2(0.0f, 0.0f);
			m_positionsRead[i] = vec2(0.0f, 0.0f);
			m_previousPositions[i] = vec2(0.0f, 0.0f);

			m_velocities[i] = vec2(0.0f);
			m_velocitiesRead[i] = vec2(0.0f);
			m_velocitiesAux[i] = vec2(0.0f);
			m_forces[i] = vec2(0.0f);
			m_continuousForcesRead[i] = vec2(0.0f);
			m_continuousForcesWrite[i] = vec2(0.0f);

			m_mass[i] = 1000.0f;
			m_invMass[i] = 0.001f;
			m_userData[i] = nullptr;
		}

		m_sdfs = std::make_shared<std::vector<std::shared_ptr<IMathExpression>>>();
	}

	Simulation2D::~Simulation2D()
	{
		stopSimulationThread();
		// Free any user data still attached to live bodies (the simulation
		// owns these pointers; removed bodies free theirs in removeObject).
		for (size_t i = 0; i < m_allocated; ++i)
		{
			delete m_userData[i];
			m_userData[i] = nullptr;
		}

		delete[] m_positions;
		delete[] m_positionsRead;
		delete[] m_positionsAux;
		delete[] m_previousPositions;
		delete[] m_velocities;
		delete[] m_velocitiesRead;
		delete[] m_velocitiesAux;
		delete[] m_forces;
		delete[] m_impulses;
		delete[] m_continuousForcesRead;
		delete[] m_continuousForcesWrite;
		delete[] m_mass;
		delete[] m_invMass;
		delete[] m_userData;
	}

	void Simulation2D::pause()
	{
		m_isPaused = true;
	}

	void Simulation2D::resume()
	{
		m_isPaused = false;
	}

	bool Simulation2D::isPaused()
	{
		return m_isPaused;
	}

#pragma region PhysicsUpdate

	void Simulation2D::update(double delta)
	{
		// Cap single-frame delta to prevent physics death spiral after stalls
		constexpr double MAX_FRAME_DELTA = 0.1; // at most 100ms per frame
		double clampedDelta = (std::min)(delta, MAX_FRAME_DELTA);

		const double maximum = static_cast<double>(MAX_STEPS) * m_fixedDeltaTime;
		double current = m_simulationDelay.load();
		while (!m_simulationDelay.compare_exchange_weak(current, (std::min)(current + clampedDelta, maximum)))
		{
		}
		{
			std::lock_guard<std::mutex> lock(m_commandMutex);
			m_commandReady.notify_one();
		}

		if (m_simulating)
			return;

		process();
	}

	void Simulation2D::enqueueCommand(PhysicsCommand command)
	{
		if (isPhysicsExecutionContext())
		{
			m_internalCommands.push_back(std::move(command));
			return;
		}
		bool shouldNotify = false;
		{
			std::lock_guard<std::mutex> lock(m_commandMutex);
			shouldNotify = !m_batchingCommands || (command.type == PhysicsCommandType::Action);
			m_pendingCommands.push_back(std::move(command));
		}
		if (shouldNotify)
		{
			m_commandReady.notify_one();
		}
	}

	void Simulation2D::enqueueAction(std::function<void()> action)
	{
		enqueueCommand({PhysicsCommandType::Action, 0, vec2(0.0f), 0.0f, std::move(action)});
	}

	void Simulation2D::executeSynchronous(std::function<void()> action)
	{
		if (isPhysicsExecutionContext())
		{
			action();
			return;
		}
		auto task = std::make_shared<std::packaged_task<void()>>(std::move(action));
		auto completed = task->get_future();
		enqueueAction([task] { (*task)(); });
		if (!m_simulating)
			processCommands();
		completed.get();
	}

	void Simulation2D::processCommands()
	{
		PhysicsExecutionScope physicsExecution;
		std::vector<PhysicsCommand> commandsToExecute;
		commandsToExecute.swap(m_internalCommands);
		std::vector<PhysicsCommand> pending;
		{
			std::lock_guard<std::mutex> cmdLock(m_commandMutex);
			if (!m_batchingCommands ||
				std::any_of(m_pendingCommands.begin(), m_pendingCommands.end(),
							[](const auto& cmd) { return cmd.type == PhysicsCommandType::Action; }))
			{
				pending.swap(m_pendingCommands);
			}
		}
		// Callback commands refer to the pre-removal IDs, so apply them before
		// game-thread removal fences and their subsequent ID remapping.
		commandsToExecute.insert(commandsToExecute.end(), std::make_move_iterator(pending.begin()),
								 std::make_move_iterator(pending.end()));

		{
			for (const auto& cmd : commandsToExecute)
			{
				switch (cmd.type)
				{
					case PhysicsCommandType::Action:
						cmd.action();
						break;
					case PhysicsCommandType::SetVelocity:
						m_velocities[cmd.id] = cmd.vectorData;
						if (!m_bodyActive[cmd.id])
						{
							std::lock_guard<std::mutex> rLock(m_readMutex);
							m_velocitiesRead[cmd.id] = cmd.vectorData;
						}
						break;
					case PhysicsCommandType::SetPosition:
						m_positions[cmd.id] = cmd.vectorData;
						m_previousPositions[cmd.id] = cmd.vectorData;
						{
							std::lock_guard<std::mutex> rLock(m_readMutex);
							m_positionsRead[cmd.id] = cmd.vectorData;
						}
						break;
					case PhysicsCommandType::SetMass:
						m_mass[cmd.id] = cmd.floatData;
						if (m_bodyType[cmd.id] == BodyType::Dynamic)
						{
							m_invMass[cmd.id] = cmd.floatData > 0.0f ? 1.0f / cmd.floatData : 0.0f;
						}
						break;
					case PhysicsCommandType::SetBodyType:
					{
						BodyType type = static_cast<BodyType>(static_cast<int>(cmd.floatData));
						m_bodyType[cmd.id] = type;
						auto it = std::find(m_fixedObjects.begin(), m_fixedObjects.end(), cmd.id);
						if (type == BodyType::Fixed)
						{
							if (it == m_fixedObjects.end())
							{
								m_fixedObjects.emplace_back(cmd.id);
							}
							m_invMass[cmd.id] = 0.0f;
							m_velocities[cmd.id] = vec2(0.0f);
							m_forces[cmd.id] = vec2(0.0f);
						}
						else if (type == BodyType::Kinematic)
						{
							if (it != m_fixedObjects.end())
							{
								m_fixedObjects.erase(it);
							}
							m_invMass[cmd.id] = 0.0f;
							m_forces[cmd.id] = vec2(0.0f);
						}
						else // Dynamic
						{
							if (it != m_fixedObjects.end())
							{
								m_fixedObjects.erase(it);
							}
							m_invMass[cmd.id] = m_mass[cmd.id] > 0.0f ? 1.0f / m_mass[cmd.id] : 0.0f;
						}
						break;
					}
					case PhysicsCommandType::Fix:
					{
						m_bodyType[cmd.id] = BodyType::Fixed;
						if (std::find(m_fixedObjects.begin(), m_fixedObjects.end(), cmd.id) == m_fixedObjects.end())
						{
							m_fixedObjects.emplace_back(cmd.id);
						}
						m_invMass[cmd.id] = 0.0f;
						m_velocities[cmd.id] = vec2(0.0f);
						m_forces[cmd.id] = vec2(0.0f);
						break;
					}
					case PhysicsCommandType::UnFix:
					{
						m_bodyType[cmd.id] = BodyType::Dynamic;
						auto it = std::find(m_fixedObjects.begin(), m_fixedObjects.end(), cmd.id);
						if (it != m_fixedObjects.end())
						{
							m_fixedObjects.erase(it);
						}
						m_invMass[cmd.id] = m_mass[cmd.id] > 0.0f ? 1.0f / m_mass[cmd.id] : 0.0f;
						break;
					}
					case PhysicsCommandType::ActivatePending:
					{
						std::lock_guard<std::recursive_mutex> lock(m_userDataMutex);
						for (size_t id = 0; id < cmd.id; ++id)
						{
							if (!m_bodyActive[id])
							{
								m_bodyActive[id] = 1;
								++m_activeSize;
							}
						}
						break;
					}
					case PhysicsCommandType::AddImpulse:
					{
						std::lock_guard<std::mutex> lock(m_externalForcesMutex);
						m_impulsesSinceLastUpdate = true;
						m_impulses[cmd.id] += cmd.vectorData * (cmd.floatData != 0.0f ? m_mass[cmd.id] : 1.0f);
						break;
					}
					case PhysicsCommandType::EnableCollision:
					{
						if (cmd.id < m_allocated)
						{
							m_collisionEnabled[cmd.id] = 1;
						}
						break;
					}
					case PhysicsCommandType::DisableCollision:
					{
						if (cmd.id < m_allocated)
						{
							m_collisionEnabled[cmd.id] = 0;
						}
						break;
					}
					case PhysicsCommandType::EnableShapeCollision:
					{
						if (cmd.id < m_allocated)
						{
							m_shapeCollisionEnabled[cmd.id] = 1;
						}
						break;
					}
					case PhysicsCommandType::DisableShapeCollision:
					{
						if (cmd.id < m_allocated)
						{
							m_shapeCollisionEnabled[cmd.id] = 0;
							m_collisionMap[cmd.id] = false;
						}
						break;
					}
					default:
						break;
				}
			}
		}
	}

	void Simulation2D::process()
	{
		PhysicsExecutionScope physicsExecution;

		int steps = 0;

		while (steps < MAX_STEPS)
		{
			processCommands();
			if (m_simulationDelay < m_fixedDeltaTime)
				break;

			auto start = std::chrono::high_resolution_clock::now();

			// Always process shape updates even if physics is paused
			{
				std::lock_guard<std::mutex> shapeLock(m_shapeUpdateMutex);
				for (auto& cmd : m_pendingShapeUpdates)
				{
					if (cmd.isRemove)
					{
						internalRemoveShape(cmd.owner, cmd.shape);
					}
					else
					{
						internalUpdateShape(cmd.owner, cmd.shape);
					}
				}
				m_pendingShapeUpdates.clear();
				m_sdfsSnapshot = m_sdfs;
			}

			if (!m_isPaused)
			{
				double timerBroad = 0, timerNarrow = 0, timerShape = 0;
				checkCollisions(timerBroad, timerNarrow, timerShape);

				auto timerForceStart = std::chrono::high_resolution_clock::now();
				applyForces();
				auto timerForceEnd = std::chrono::high_resolution_clock::now();
				double timerCollisionEvents =
					std::chrono::duration<double, std::milli>(timerForceEnd - timerForceStart).count();

				auto timerIntStart = std::chrono::high_resolution_clock::now();
				// 1. Predict where particles will go based on velocity and forces
				integratePredict((float)m_fixedDeltaTime);

				// 2. Iteratively solve constraints (Push/Pull particles to their exact distances)
				{
					std::lock_guard<std::mutex> structLock(m_structuralMutex);
					for (int iter = 0; iter < m_relaxationSteps; iter++)
					{
						solveConstraints();
					}
				}

				// 3. Derive the exact velocity based on how much the constraints moved the particles
				integrateVelocity((float)m_fixedDeltaTime);
				auto timerIntEnd = std::chrono::high_resolution_clock::now();
				double timerIntegration =
					std::chrono::duration<double, std::milli>(timerIntEnd - timerIntStart).count();

				{
					std::lock_guard<std::mutex> lock(m_statsMutex);
					// Exponential moving average (10% new value, 90% old value)
					m_stats.broadPhaseMs = m_stats.broadPhaseMs * 0.9 + timerBroad * 0.1;
					m_stats.narrowPhaseMs = m_stats.narrowPhaseMs * 0.9 + timerNarrow * 0.1;
					m_stats.shapeEvaluationMs = m_stats.shapeEvaluationMs * 0.9 + timerShape * 0.1;
					m_stats.collisionEventsMs = m_stats.collisionEventsMs * 0.9 + timerCollisionEvents * 0.1;
					m_stats.integrationMs = m_stats.integrationMs * 0.9 + timerIntegration * 0.1;
				}

				{
					// m_simulationTime += m_fixedDeltaTime;
					// m_simulationTime.fetch_add(m_fixedDeltaTime);
					double current = m_simulationTime.load();
					while (!m_simulationTime.compare_exchange_weak(current, current + m_fixedDeltaTime))
					{
						// If another thread modifies m_simulationTime before we do,
						// compare_exchange_weak fails, updates 'current' to the new value,
						// and the loop tries again.
					}

					// Notify collision callback
					if (m_stepCallback)
					{
						std::lock_guard<std::recursive_mutex> dataLock(m_userDataMutex);
						m_stepCallback(m_callbackUserData);
					}
				}
			}

			++steps;
			{
				// std::lock_guard<std::mutex> lock(g_simulationTimeMutex); // Lock the mutex
				m_simulationDelay -= m_fixedDeltaTime;
			}

			auto end = std::chrono::high_resolution_clock::now();
			std::chrono::duration<double, std::milli> durationMs = end - start;

			{
				std::lock_guard<std::mutex> lock(m_statsMutex);
				m_stats.timePerStepMs = durationMs.count();
				m_stats.simulationRatio =
					durationMs.count() > 0.0 ? (m_fixedDeltaTime * 1000.0) / durationMs.count() : 0.0;
			}
		}
	}

	double Simulation2D::getSimulationTime()
	{
		// std::lock_guard<std::mutex> lock(g_simulationTimeMutex);
		return m_simulationTime;
	}

	void Simulation2D::setSimulationTime(double time)
	{
		m_simulationTime.store(time);
	}
	void Simulation2D::setUserData(SimulationID id, std::unique_ptr<BodyUserData> data)
	{
		WEIRD_ASSERT(!isPhysicsExecutionContext(), "setUserData() may not be called from physics execution context");

		std::lock_guard<std::recursive_mutex> lock(m_userDataMutex);

		// Bounds-check against m_allocated, not m_size: bodies can carry user
		// data before they are activated (ActivatePending) later in the frame.
		WEIRD_ASSERT(id < m_allocated, "setUserData() called with invalid simulation id");

		// Free any prior data attached to this body before overwriting.
		delete m_userData[id];
		m_userData[id] = data.release();
	}

	BodyUserData* Simulation2D::getUserData(SimulationID id)
	{
		if (id >= m_allocated)
			return nullptr;

		std::lock_guard<std::recursive_mutex> lock(m_userDataMutex);
		return m_userData[id];
	}

	void Simulation2D::startSimulationThread()
	{
		process(); // Process any pending before starting the thread

		m_simulating = true;

		m_simulationThread = std::thread(&Simulation2D::runSimulationThread, this);
		m_physicsThreadId = m_simulationThread.get_id();
	}

	void Simulation2D::stopSimulationThread()
	{
		if (!m_simulating)
			return;

		{
			std::lock_guard<std::mutex> lock(m_commandMutex);
			m_simulating = false;
		}
		m_commandReady.notify_one();
		m_simulationThread.join();
	}

	void Simulation2D::checkCollisions(double& broadPhaseMs, double& narrowPhaseMs, double& shapeEvaluationMs)
	{
		auto timerStart = std::chrono::high_resolution_clock::now();
		// Detect collisions

		m_collisions.clear();

		// Spatial hash grid (broadphase)
		const int TABLE_SIZE = 8191; // A prime number for better hashing

		// Reset the head array for this frame
		std::fill(m_head.begin(), m_head.end(), -1);

		// Ensure the next array is large enough to hold all particles
		if (m_next.size() < m_size)
		{
			m_next.resize(std::max((size_t)m_size, m_maxSize), -1);
		}

		// Cell size should be exactly the maximum interaction distance (the diameter)
		float invCellSize = 1.0f / m_diameter;

		// Fast hash function to convert a 2D grid coordinate into an array index
		auto getHash = [](int gx, int gy) -> int
		{
			constexpr int p1 = 73856093;
			constexpr int p2 = 19349663;
			int hash = (gx * p1) ^ (gy * p2);
			hash = hash % TABLE_SIZE;
			if (hash < 0)
				hash += TABLE_SIZE; // Handle negative coordinates safely
			return hash;
		};

		// Insert all particles into the spatial grid
		for (int i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i] || !m_collisionEnabled[i])
				continue;
			// Calculate which grid cell the particle is in
			int gx = static_cast<int>(std::floor(m_positions[i].x * invCellSize));
			int gy = static_cast<int>(std::floor(m_positions[i].y * invCellSize));

			int hash = getHash(gx, gy);

			// Insert at the head of the linked list for this cell
			m_next[i] = m_head[hash];
			m_head[hash] = i;
		}

		// Update the spatial grid snapshot for read-only access (e.g. by raymarching in the main thread)
		{
			// TODO: [PERFORMANCE] Avoid heap allocation every physics step.
			// Currently, we allocate a new std::shared_ptr and its internal std::vector buffers
			// (head, next, positions) on the heap every single time this function runs.
			// While std::shared_ptr safely manages the memory lifecycle for the main thread,
			// this causes unnecessary memory fragmentation and malloc overhead.
			//
			// PROPOSED SOLUTION: Implement an Object Pool (e.g. std::vector<SpatialGridSnapshot*>)
			// with a custom std::shared_ptr deleter. Instead of allocating a new object here,
			// pop an old one from the pool (which reuses the vector capacities). When the main
			// thread's shared_ptr reference count drops to 0, the custom deleter should push
			// the object back into the pool instead of deleting it.
			auto snapshot = std::make_shared<SpatialGridSnapshot>();
			snapshot->head = m_head;
			snapshot->next = m_next;
			snapshot->positions.assign(m_positions, m_positions + m_size);
			snapshot->invCellSize = invCellSize;
			snapshot->radious = m_radious;

			std::lock_guard<std::mutex> lock(m_spatialGridSnapshotMutex);
			m_spatialGridSnapshot = snapshot;
		}

		auto timerBroad = std::chrono::high_resolution_clock::now();
		broadPhaseMs = std::chrono::duration<double, std::milli>(timerBroad - timerStart).count();

		// Check for collisions using the grid
		for (int i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i] || !m_collisionEnabled[i])
				continue;
			int gx = static_cast<int>(std::floor(m_positions[i].x * invCellSize));
			int gy = static_cast<int>(std::floor(m_positions[i].y * invCellSize));

			// Only check the 9 neighboring cells (including the particle's own cell)
			for (int dx = -1; dx <= 1; dx++)
			{
				for (int dy = -1; dy <= 1; dy++)
				{
					int hash = getHash(gx + dx, gy + dy);
					int j = m_head[hash];

					// Traverse the linked list of particles in this cell
					while (j != -1)
					{
						// Prevents checking a particle against itself
						// Ensures we only check each pair once
						if (i < j)
						{
							vec2 ij = m_positions[j] - m_positions[i];
							float distanceSquared = (ij.x * ij.x) + (ij.y * ij.y);

							if (distanceSquared < m_diameterSquared)
							{
								m_collisions.emplace_back(Collision(i, j, ij));
							}
						}

						j = m_next[j]; // Move to the next particle in the cell
					}
				}
			}
		}

		auto timerNarrow = std::chrono::high_resolution_clock::now();
		narrowPhaseMs = std::chrono::duration<double, std::milli>(timerNarrow - timerBroad).count();

		// Shape collisions
		for (size_t i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i] || !m_shapeCollisionEnabled[i])
				continue;
			if (m_bodyType[i] == BodyType::Fixed)
				continue;
			vec2& p = m_positions[i];

			// Check
			bool currentCollision = false;
			PhysicsShapeCollisionEvent collisionEvent{};
			collisionEvent.body = static_cast<SimulationID>(i);

			// Static shapes
			int shapeIdx;
			float d = map(p, shapeIdx);
			collisionEvent.shape = shapeIdx;

			bool previousCollision = m_collisionMap[i];
			float hysteresis = previousCollision ? 0.02f : 0.0f;

			if (d < (m_radious + hysteresis))
			{
				float d1 = map(p + vec2(EPSILON, 0.0f)) - map(p - vec2(EPSILON, 0.0f));
				float d2 = map(p + vec2(0.0f, EPSILON)) - map(p - vec2(0.0f, EPSILON));
				vec2 grad(d1, d2);
				float gradLen = glm::length(grad);
				collisionEvent.normal = gradLen > 0.0f ? grad / gradLen : vec2(0.0f, 1.0f);
				WEIRD_ASSERT(!std::isnan(collisionEvent.normal.x) && !std::isnan(collisionEvent.normal.y),
							 "NaN normal in shape collision calculation");

				float distanceAtSurface = map(p - m_radious * collisionEvent.normal);
				if (distanceAtSurface <= hysteresis)
				{
					float penetration = 0.0f;
					if (distanceAtSurface <= 0.0f)
					{
						if (d >= 0.0f)
						{
							// The signs confirm a crossing on this segment. Interpolate its position
							// using both samples; this is exact when the field varies linearly here.
							float surfaceDistance = m_radious * d / (d - distanceAtSurface);
							penetration = m_radious - surfaceDistance;
						}
						else
						{
							// Preserve the existing response when the center is already inside.
							// Gradient scaling is a local approximation, not an exact distance.
							float gradMag = gradLen / (2.0f * EPSILON);
							float distanceScale = gradMag > 0.05f && gradMag < 1.0f ? gradMag : 1.0f;
							penetration = (std::min)(-distanceAtSurface / distanceScale, m_radious - d / distanceScale);
						}
					}

					currentCollision = true;
					collisionEvent.penetration = std::max(0.0f, penetration);
					collisionEvent.position = p - (0.5f * collisionEvent.normal);
					collisionEvent.velocity = m_velocities[i];
					collisionEvent.friction = 0.05f;
					collisionEvent.absortion = 10.0f;
				}
			}

			if (currentCollision != previousCollision)
			{
				if (currentCollision)
				{
					// Inform of new collision
					collisionEvent.state = CollisionState::START;
					m_collisionQueue.push_back(collisionEvent);
				}
				else
				{
					// Inform of end of collision
					collisionEvent.state = CollisionState::END;
					m_collisionQueue.push_back(collisionEvent);
				}

				m_collisionMap[i] = currentCollision;
			}
			else if (currentCollision)
			{
				collisionEvent.state = CollisionState::CONTINUE;
				m_collisionQueue.push_back(collisionEvent);
			}
		}

		auto timerShape = std::chrono::high_resolution_clock::now();
		shapeEvaluationMs = std::chrono::duration<double, std::milli>(timerShape - timerNarrow).count();
	}

	void Simulation2D::solveCollisionsPositionBased()
	{
		// Calculate forces
		for (auto it = m_collisions.begin(); it != m_collisions.end(); ++it)
		{
			Collision col = *it;
			float lenSq = glm::length2(col.AB);
			vec2 normal = lenSq > 0.0f ? col.AB / std::sqrt(lenSq) : vec2(1.0f, 0.0f);
			float len = std::sqrt(lenSq);
			vec2 penetration = 0.5f * ((m_radious + m_radious) - len) * normal;
			WEIRD_ASSERT(!std::isnan(penetration.x) && !std::isnan(penetration.y),
						 "NaN penetration in solveCollisionsPositionBased");

			m_positions[col.A] -= penetration;
			m_positions[col.B] += penetration;
		}
	}

	// static float fOpUnionSoft(float a, float b, float r)
	// {
	// 	r *= 1.0f; // 4.0f orignal wtf
	// 	float h = std::max(r - abs(a - b), 0.0f);
	// 	return std::min(a, b) - h * h * 0.25f / r;
	// }

	// // Smooth subtraction (a - b), 2D SDF
	// static float fOpSubSoft(float a, float b, float r)
	// {
	// 	return -fOpUnionSoft(b, -a, r);
	// }

	float Simulation2D::map(vec2 p)
	{
		int dummy;
		return map(p, dummy);
	}

	float Simulation2D::map(vec2 p, int& closestShape)
	{
		WEIRD_ASSERT(!std::isnan(p.x) && !std::isnan(p.y), "map() called with NaN position coordinates");
		WEIRD_ASSERT(!std::isinf(p.x) && !std::isinf(p.y), "map() called with infinite position coordinates");

		closestShape = 0;

		float d = 1000.0f;

		int currentLayer = -1;
		float currentLayerDist = 100000.0f;
		int currentLayerClosestShape = 0;

		auto flushLayer = [&]()
		{
			if (currentLayer != -1 && currentLayer != Shape::GLOBAL_LAYER)
			{
				if (currentLayerDist < d)
				{
					d = currentLayerDist;
					closestShape = currentLayerClosestShape;
				}
			}
		};

		const float simTime = static_cast<float>(m_simulationTime);
		const float audioVol = m_audioVolume.load(std::memory_order_relaxed);
		auto evalObjectDist = [&](const DistanceFieldObject2D& obj, float& outDist) -> bool
		{
			if (obj.gpuShapeId < Shape2D::BuiltinCount)
			{
				outDist = Shape2D::evalPackedBuiltin(obj.gpuShapeId, obj.packedFlags, obj.packedOutline, obj.packedP0,
													 obj.packedP1, p, simTime);
				return true;
			}

			if (!m_sdfsSnapshot || obj.distanceFieldId >= m_sdfsSnapshot->size() ||
				!(*m_sdfsSnapshot)[obj.distanceFieldId])
			{
				return false;
			}

			float params[12];
			packSdfParameters(params, obj.parameters, simTime, p, audioVol);
			outDist = (*m_sdfsSnapshot)[obj.distanceFieldId]->getValue(params);
			return true;
		};

		// m_objects is kept sorted by (layer, order, insertionSeq), so GLOBAL_LAYER always runs last.
		for (int i = 0; i < static_cast<int>(m_objects.size()); i++)
		{
			DistanceFieldObject2D& obj = m_objects[i];

			const int layer = static_cast<int>(obj.layer);
			if (layer != currentLayer)
			{
				flushLayer();
				currentLayer = layer;
				currentLayerDist = 100000.0f;
				currentLayerClosestShape = i;
			}

			float dist = 10000.0f;
			if (!evalObjectDist(obj, dist))
			{
				continue;
			}
			WEIRD_ASSERT(!std::isnan(dist), "NAN in layer shape");

			const bool isGlobal = (obj.layer == Shape::GLOBAL_LAYER);
			float& targetDist = isGlobal ? d : currentLayerDist;
			int& targetClosest = isGlobal ? closestShape : currentLayerClosestShape;
			const float prevDist = targetDist;

			// Combination
			switch (obj.combinationId)
			{
				case CombinationType::Addition:
				{
					targetDist = std::min(targetDist, dist);
					break;
				}
				case CombinationType::Subtraction:
				{
					targetDist = std::max(targetDist, -dist);
					break;
				}
				case CombinationType::Intersection:
				{
					targetDist = std::max(targetDist, dist);
					break;
				}
				case CombinationType::SmoothAddition:
				{
					targetDist = fOpUnionSoft(targetDist, dist, obj.smoothRadius);
					break;
				}
				case CombinationType::SmoothSubtraction:
				{
					targetDist = fOpSubSoft(targetDist, dist, obj.smoothRadius);
					break;
				}
				default:
					break;
			}

			if (targetDist < prevDist)
			{
				targetClosest = i;
			}
		}

		flushLayer();

		return d - 0.05f;
	}

	void Simulation2D::applyForces()
	{
		// External forces
		{
			std::lock_guard<std::mutex> lock(m_externalForcesMutex);

			for (size_t i = 0; i < m_size; i++)
			{
				if (!m_bodyActive[i])
					continue;
				m_forces[i] += m_continuousForcesRead[i];
			}

			if (m_impulsesSinceLastUpdate)
			{
				bool anyPendingLeft = false;
				for (size_t i = 0; i < m_size; i++)
				{
					if (m_impulses[i] == vec2(0.0f))
						continue;

					if (!m_bodyActive[i])
					{
						anyPendingLeft = true;
						continue;
					}
					m_forces[i] += m_impulses[i];
					m_impulses[i] = vec2(0.0f);
				}
				m_impulsesSinceLastUpdate = anyPendingLeft;
			}
		}

		// Sphere collisions
		for (auto it = m_collisions.begin(); it != m_collisions.end(); ++it)
		{
			Collision col = *it;
			if (!m_collisionEnabled[col.A] || !m_collisionEnabled[col.B])
				continue;

			float lengthSquared = glm::length2(col.AB);
			vec2 normal = lengthSquared > 0.0f ? col.AB / std::sqrt(lengthSquared) : vec2(1.0f, 0.0f);
			WEIRD_ASSERT(!std::isnan(normal.x) && !std::isnan(normal.y), "NaN normal in sphere-sphere collision");
			float penetration = (m_radious + m_radious) - std::sqrt(lengthSquared);

			// Position depenetration for kinematic/fixed vs dynamic bodies
			if (m_invMass[col.A] == 0.0f && m_invMass[col.B] > 0.0f)
			{
				m_positions[col.B] += penetration * normal;
			}
			else if (m_invMass[col.B] == 0.0f && m_invMass[col.A] > 0.0f)
			{
				m_positions[col.A] -= penetration * normal;
			}

			// Impulse method
			float restitution = 0.5f;
			vec2 vRel = m_velocities[col.B] - m_velocities[col.A];
			float velocityAlongNormal = glm::dot(normal, vRel);
			float impulseMagnitude = 0.0f;

			if (velocityAlongNormal < 0.0f)
			{
				float invMassSum = m_invMass[col.A] + m_invMass[col.B];
				if (invMassSum > 0.0f)
				{
					impulseMagnitude = -(1 + restitution) * velocityAlongNormal / invMassSum;
				}
			}

			// Penalty method
			vec2 penalty = m_push * penetration * normal;

			// Notify collision callback before applying the response so the
			// scene can ignore specific pairs
			if (m_collisionCallback)
			{
				vec2 contactPos = m_positions[col.A] + 0.5f * col.AB;
				PhysicsCollisionEvent event{col.A, col.B, contactPos, normal, vRel, impulseMagnitude};
				{
					std::lock_guard<std::recursive_mutex> dataLock(m_userDataMutex);
					m_collisionCallback(event, m_callbackUserData);
				}
				if (event.ignoreCollision)
					continue;
			}

			// Apply impulse if objects are moving towards each other
			if (velocityAlongNormal < 0.0f && impulseMagnitude != 0.0f)
			{
				vec2 impulse = impulseMagnitude * normal;

				m_velocities[col.A] -= m_invMass[col.A] * impulse;
				m_velocities[col.B] += m_invMass[col.B] * impulse;
			}

			// Tangential friction (Coulomb + viscous). Acceleration-based like the
			// shape-collision path: both bodies get the same velocity drop, so the
			// response does not depend on the mass ratio (same philosophy as the
			// mass-normalized penalty below). vRelT is unaffected by the normal
			// impulse above, so the pre-impulse vRel can be reused.
			vec2 vRelT = vRel - velocityAlongNormal * normal;
			float speedT = glm::length(vRelT);
			if (speedT > EPSILON)
			{
				const float contactFriction = m_contactFriction.load(std::memory_order_relaxed);
				vec2 tangent = vRelT / speedT;
				float normalAcceleration = m_push * penetration;
				float coulombDrop = contactFriction * normalAcceleration * m_fixedDeltaTimeF;
				float viscousDrop = contactFriction * speedT * 10.0f * m_fixedDeltaTimeF;
				float drop = std::min(coulombDrop + viscousDrop, 0.5f * speedT);

				// Fixed bodies must not gain velocity: unlike the impulse and penalty
				// paths, this writes velocity directly (not scaled by inverse mass).
				if (m_invMass[col.A] > 0.0f)
					m_velocities[col.A] += drop * tangent;
				if (m_invMass[col.B] > 0.0f)
					m_velocities[col.B] -= drop * tangent;
			}

			// Apply penalty
			m_forces[col.A] -= m_mass[col.A] * penalty;
			m_forces[col.B] += m_mass[col.B] * penalty;
		}

		// Shape collisions
		for (auto& collisionEvent : m_collisionQueue)
		{
			if (!m_shapeCollisionEnabled[collisionEvent.body])
				continue;

			// Send event
			if (m_shapeCollisionCallback)
			{
				std::lock_guard<std::recursive_mutex> dataLock(m_userDataMutex);
				m_shapeCollisionCallback(collisionEvent, m_callbackUserData); // Scene can modify values
			}

			if (collisionEvent.state == CollisionState::END)
				continue;

			SimulationID bodyId = collisionEvent.body;
			if (m_bodyType[bodyId] == BodyType::Kinematic)
			{
				if (collisionEvent.penetration > 0.0f)
				{
					// PBD direct depenetration
					m_positions[bodyId] += collisionEvent.penetration * collisionEvent.normal;
				}

				// Clip velocity into the surface (slide along tangent)
				float vn = glm::dot(m_velocities[bodyId], collisionEvent.normal);
				if (vn < 0.0f)
				{
					m_velocities[bodyId] -= vn * collisionEvent.normal;
				}
				continue;
			}
			else if (m_bodyType[bodyId] == BodyType::Fixed)
			{
				continue;
			}

			// Use the current velocity of the body for accurate response
			vec2 vel = m_velocities[collisionEvent.body];

			float v_n = glm::dot(vel, collisionEvent.normal);
			vec2 vel_t = vel - (v_n * collisionEvent.normal);
			float speed_t = length(vel_t);

			// Penalty normal acceleration
			float penetrationSquared = collisionEvent.penetration * collisionEvent.penetration;
			float normalAcceleration = m_push * penetrationSquared;

			// Safety clamp to prevent explosive catapult forces from SDF corner / union distortion
			constexpr float MAX_PENALTY_ACCELERATION = 500.0f;
			normalAcceleration = std::min(normalAcceleration, MAX_PENALTY_ACCELERATION);

			// Apply Tangential Friction
			if (speed_t > EPSILON)
			{
				// Coulomb friction (constant sliding resistance based on normal force)
				float coulombDrop = collisionEvent.friction * normalAcceleration * m_fixedDeltaTimeF;

				// Viscous friction (increases with speed to slow it down more when moving fast)
				float viscousDrop = collisionEvent.friction * speed_t * 10.0f * m_fixedDeltaTimeF;

				float totalDrop = coulombDrop + viscousDrop;

				// Clamp velocity drop so it never reverses the direction (fixes low-speed jitter)
				float drop = std::min(totalDrop, speed_t);

				m_velocities[collisionEvent.body] -= drop * (vel_t / speed_t);
			}

			// Absorption (Damping on the normal axis to prevent infinite bouncing)
			// Apply damping proportional to the normal velocity
			float dampingDrop = collisionEvent.absortion * v_n * m_fixedDeltaTimeF;
			if (v_n > 0.0f)
			{
				dampingDrop = std::min(dampingDrop, v_n);
			}
			else
			{
				dampingDrop = std::max(dampingDrop, v_n);
			}
			m_velocities[collisionEvent.body] -= dampingDrop * collisionEvent.normal;

			// Penalty
			vec2 force = m_mass[collisionEvent.body] * normalAcceleration * collisionEvent.normal;

			m_forces[collisionEvent.body] += force;
		}

		m_collisionQueue.clear();

		// Apply extra forces
		const float gravity = m_gravity.load(std::memory_order_relaxed);
		for (size_t i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i])
				continue;
			vec2& p = m_positions[i];
			// vec2& force = m_forces[i];

			// Gravity
			if (!m_attracttionEnabled)
			{
				m_forces[i].y += m_mass[i] * gravity;
			}
		}
	}

	void Simulation2D::solveConstraints()
	{
		for (auto it = m_distanceConstraints.begin(); it != m_distanceConstraints.end(); ++it)
		{
			DistanceConstraint constraint = *it;
			if (!m_bodyActive[constraint.A] || !m_bodyActive[constraint.B])
				continue;

			vec2 v = m_positions[constraint.B] - m_positions[constraint.A];
			float distance = length(v);
			if (distance <= EPSILON)
				continue; // Prevent division by zero

			vec2 n = v / distance; // Normalized direction

			// Get inverse masses
			float wA = m_invMass[constraint.A];
			float wB = m_invMass[constraint.B];
			float wSum = wA + wB;

			if (wSum == 0.0f)
				continue; // Both objects are infinite mass/fixed

			// How far off are we?
			float error = distance - constraint.Distance;

			// Calculate correction proportional to mass
			vec2 correctionVector = n * (error / wSum);

			float stiffness = std::clamp(constraint.K, 0.0f, 1.0f); // 1.0f -> 100% correction per iteration

			m_positions[constraint.A] += wA * correctionVector * stiffness;
			m_positions[constraint.B] -= wB * correctionVector * stiffness;
		}

		// TODO: implement this position based or move out of relaxation
		// for (auto it = m_gravitationalConstraints.begin(); it != m_gravitationalConstraints.end(); ++it)
		// {
		// 	GravitationalConstraint constraint = *it;
		//
		// 	vec2 v = m_positions[constraint.B] - m_positions[constraint.A];
		// 	vec2 n = normalize(v);
		// 	float distance = length(v);
		//
		// 	float f = constraint.g * (m_mass[constraint.A] * m_mass[constraint.B]) / (distance * distance);
		//
		// 	m_forces[constraint.A] += f * n;
		// 	m_forces[constraint.B] -= f * n;
		// }
	}

	void Simulation2D::integratePredict(const float timeStep)
	{
		for (size_t i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i])
				continue;
			// Store current position
			m_previousPositions[i] = m_positions[i];

			if (m_bodyType[i] == BodyType::Kinematic)
			{
				m_positions[i] += m_velocities[i] * timeStep;
				m_forces[i] = vec2(0.0f);
				continue;
			}
			else if (m_bodyType[i] == BodyType::Fixed)
			{
				m_forces[i] = vec2(0.0f);
				continue;
			}

			// Apply forces to velocity (v = v + a*dt)
			vec2 acc = m_forces[i] * m_invMass[i];
			m_velocities[i] += acc * timeStep;

			// Predict new position (p = p + v*dt)
			m_positions[i] += m_velocities[i] * timeStep;

			WEIRD_ASSERT(!std::isnan(m_positions[i].x) && !std::isnan(m_positions[i].y),
						 "integratePredict resulted in NaN position");
			WEIRD_ASSERT(!std::isnan(m_velocities[i].x) && !std::isnan(m_velocities[i].y),
						 "integratePredict resulted in NaN velocity");

			// Clear forces for next frame
			m_forces[i] = vec2(0.0f);
		}
	}

	void Simulation2D::integrateVelocity(const float timeStep)
	{
		float invTimeStep = 1.0f / timeStep;
		const float damping = m_damping.load(std::memory_order_relaxed);
		for (size_t i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i])
				continue;

			// Kinematic and Fixed bodies preserve their velocity without damping or position rewriting
			if (m_bodyType[i] == BodyType::Kinematic || m_bodyType[i] == BodyType::Fixed)
				continue;

			// How much did the particle actually move after constraints pushed it around?
			vec2 newVelocity = (m_positions[i] - m_previousPositions[i]) * invTimeStep;

			// Apply damping and store
			m_velocities[i] = newVelocity * (1.0f - damping);

			WEIRD_ASSERT(!std::isnan(m_velocities[i].x) && !std::isnan(m_velocities[i].y),
						 "integrateVelocity resulted in NaN velocity");
		}

		// Publish active slots' simulated state; pending/unactivated slots preserve their
		// initialized read-buffer transforms and velocities across buffer swaps below.
		for (size_t i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i])
				continue;
			m_positionsAux[i] = m_positions[i];
			m_velocitiesAux[i] = m_velocities[i];
		}

		// swap buffers
		{
			std::lock_guard<std::mutex> lock(m_readMutex);
			const size_t totalAllocated = m_allocated.load();
			for (size_t i = 0; i < totalAllocated; ++i)
			{
				if (i >= m_size || !m_bodyActive[i])
				{
					m_positionsAux[i] = m_positionsRead[i];
					m_velocitiesAux[i] = m_velocitiesRead[i];
				}
			}

			vec2* aux = m_positionsAux;
			m_positionsAux = m_positionsRead;
			m_positionsRead = aux;

			aux = m_velocitiesAux;
			m_velocitiesAux = m_velocitiesRead;
			m_velocitiesRead = aux;
		}
	}

#pragma endregion

	SimulationID Simulation2D::generateSimulationID()
	{
		WEIRD_ASSERT(!isPhysicsExecutionContext(), "Body creation is main-thread only");
		const auto id = static_cast<SimulationID>(m_allocated.load());
		if (id >= m_maxSize)
			throw std::length_error("Simulation2D body capacity exceeded");
		{
			std::lock_guard<std::mutex> lock(m_readMutex);
			m_positionsRead[id] = vec2(0.0f);
			m_positionsAux[id] = vec2(0.0f);
			m_velocitiesRead[id] = vec2(0.0f);
			m_velocitiesAux[id] = vec2(0.0f);
		}
		++m_allocated;
		enqueueAction(
			[this, id]
			{
				m_positions[id] = vec2(0.0f);
				m_previousPositions[id] = vec2(0.0f);
				m_velocities[id] = vec2(0.0f);
				m_forces[id] = vec2(0.0f);
				m_impulses[id] = vec2(0.0f);
				m_continuousForcesRead[id] = vec2(0.0f);
				m_continuousForcesWrite[id] = vec2(0.0f);
				m_mass[id] = 1.0f;
				m_invMass[id] = 1.0f;
				m_bodyType[id] = BodyType::Dynamic;
				m_collisionMap[id] = false;
				m_collisionEnabled[id] = 1;
				m_shapeCollisionEnabled[id] = 1;
				m_positionsAux[id] = vec2(0.0f);
				m_velocitiesAux[id] = vec2(0.0f);
				std::lock_guard<std::recursive_mutex> lock(m_userDataMutex);
				m_bodyActive[id] = 0;
				m_size = id + 1;
				auto it = std::find(m_fixedObjects.begin(), m_fixedObjects.end(), id);
				if (it != m_fixedObjects.end())
				{
					m_fixedObjects.erase(it);
				}
			});
		return id;
	}

	void Simulation2D::activatePendingBodies()
	{
		// Capture the completed batch, never a live allocation counter on the worker.
		enqueueCommand({PhysicsCommandType::ActivatePending, static_cast<SimulationID>(m_allocated.load())});
	}

	void Simulation2D::beginCommandBatch()
	{
		std::lock_guard<std::mutex> lock(m_commandMutex);
		m_batchingCommands = true;
	}

	void Simulation2D::endCommandBatch()
	{
		{
			std::lock_guard<std::mutex> lock(m_commandMutex);
			m_batchingCommands = false;
		}
		m_commandReady.notify_one();
	}

	void Simulation2D::removeObject(SimulationID id)
	{
		WEIRD_ASSERT(!isPhysicsExecutionContext(), "Body removal is main-thread only");
		executeSynchronous([this, id] { removeBodyAtBoundary(id); });
	}

	void Simulation2D::removeBodyAtBoundary(SimulationID id)
	{
		std::scoped_lock lock(m_structuralMutex, m_externalForcesMutex, m_fixMutex, m_readMutex, m_userDataMutex);

		if (m_size == 0 || id >= m_size)
		{
			return;
		}

		if (m_bodyActive[id])
			--m_activeSize;
		auto toId = id;
		auto fromId = m_size - 1;
		m_bodyActive[toId] = m_bodyActive[fromId];
		m_bodyActive[fromId] = 0;
		m_collisionEnabled[toId] = m_collisionEnabled[fromId];
		m_collisionEnabled[fromId] = 1;
		m_shapeCollisionEnabled[toId] = m_shapeCollisionEnabled[fromId];
		m_shapeCollisionEnabled[fromId] = 1;
		m_bodyType[toId] = m_bodyType[fromId];
		m_bodyType[fromId] = BodyType::Dynamic;

		if (toId != fromId)
		{
			// The simulation owns user data: free the removed body's data and
			// move the swapped body's data along with it.
			delete m_userData[toId];
			m_userData[toId] = m_userData[fromId];
			m_userData[fromId] = nullptr;

			m_positions[toId] = m_positions[fromId];
			m_positionsRead[toId] = m_positionsRead[fromId];
			m_positionsAux[toId] = m_positionsAux[fromId];
			m_previousPositions[toId] = m_previousPositions[fromId];
			m_velocities[toId] = m_velocities[fromId];
			m_velocitiesRead[toId] = m_velocitiesRead[fromId];
			m_velocitiesAux[toId] = m_velocitiesAux[fromId];
			m_forces[toId] = m_forces[fromId];
			m_impulses[toId] = m_impulses[fromId];
			m_continuousForcesRead[toId] = m_continuousForcesRead[fromId];
			m_continuousForcesWrite[toId] = m_continuousForcesWrite[fromId];
			m_mass[toId] = m_mass[fromId];
			m_invMass[toId] = m_invMass[fromId];

			if (toId < m_collisionMap.size() && fromId < m_collisionMap.size())
			{
				m_collisionMap[toId] = m_collisionMap[fromId];
			}
		}
		else
		{
			// Removing the last body: just free its user data.
			delete m_userData[toId];
			m_userData[toId] = nullptr;
		}

		// Fix constraints (potentially slow...)

		// Remove constraints that affect deleted object
		auto RemoveByID = [toId](auto& container)
		{
			container.erase(std::remove_if(container.begin(), container.end(), [toId](const auto& constraint)
										   { return constraint.A == toId || constraint.B == toId; }),
							container.end());
		};

		RemoveByID(m_distanceConstraints);
		RemoveByID(m_gravitationalConstraints);

		// Remove all occurrences deleted id
		m_fixedObjects.erase(std::remove(m_fixedObjects.begin(), m_fixedObjects.end(), toId), m_fixedObjects.end());

		// If a constraint targeted the moved object, change it to its new id
		auto ChangeByID = [fromId, toId](auto& container)
		{
			for (auto& constraint : container)
			{
				if (constraint.A == fromId)
				{
					constraint.A = toId;
				}
				if (constraint.B == fromId)
				{
					constraint.B = toId;
				}
			}
		};

		ChangeByID(m_distanceConstraints);
		ChangeByID(m_gravitationalConstraints);

		// Find if moved object is fixed
		auto it = std::find(m_fixedObjects.begin(), m_fixedObjects.end(), fromId);

		// If it is, fix it at its new id
		if (it != m_fixedObjects.end())
		{
			int index = static_cast<int>(it - m_fixedObjects.begin());
			m_fixedObjects[index] = toId;
		}

		// Adjust size
		m_size--;
		m_allocated--;
	}

	size_t Simulation2D::getSize()
	{
		return m_activeSize.load();
	}

	void Simulation2D::addImpulseForce(SimulationID id, const vec2& impulse, bool massIndependent)
	{
		WEIRD_ASSERT(id < m_allocated, "addImpulseForce called with invalid simulation id");
		WEIRD_ASSERT(!std::isnan(impulse.x) && !std::isnan(impulse.y), "addImpulseForce called with NaN impulse");

		enqueueCommand(
			{PhysicsCommandType::AddImpulse, id, impulse * m_simulationFrequency, massIndependent ? 1.0f : 0.0f});
	}

	void Simulation2D::setContinuousForce(SimulationID id, const vec2& force, bool massIndependent)
	{
		WEIRD_ASSERT(id < m_allocated, "setContinuousForce called with invalid simulation id");
		WEIRD_ASSERT(!std::isnan(force.x) && !std::isnan(force.y), "setContinuousForce called with NaN force");
		enqueueAction([=, this] { m_continuousForcesWrite[id] = force * (massIndependent ? m_mass[id] : 1.0f); });
	}

	void Simulation2D::swapContinuousForces()
	{
		enqueueAction(
			[this]
			{
				std::swap(m_continuousForcesRead, m_continuousForcesWrite);
				std::fill_n(m_continuousForcesWrite, m_size, vec2(0.0f));
			});
	}

	void Simulation2D::addSpring(SimulationID a, SimulationID b, float stiffness, float distance)
	{
		if (!isPhysicsExecutionContext())
		{
			enqueueAction([=, this] { addSpring(a, b, stiffness, distance); });
			return;
		}

		if (a == b)
			return;

		WEIRD_ASSERT(a < m_allocated && b < m_allocated, "addSpring called with invalid simulation id");
		WEIRD_ASSERT(!std::isnan(distance) && distance >= 0.0f, "addSpring called with negative or NaN distance");
		WEIRD_ASSERT(!std::isnan(stiffness) && stiffness >= 0.0f, "addSpring called with negative or NaN stiffness");

		float clampedStiffness = std::clamp(stiffness, 0.0f, 1.0f);
		float k = m_relaxationSteps > 0
					  ? 1.0f - std::pow(1.0f - clampedStiffness, 1.0f / static_cast<float>(m_relaxationSteps))
					  : clampedStiffness;

		std::lock_guard<std::mutex> lock(m_structuralMutex);
		m_distanceConstraints.emplace_back(a, b, distance, k);
	}

	void Simulation2D::addPositionConstraint(SimulationID a, SimulationID b, float distance)
	{
		if (!isPhysicsExecutionContext())
		{
			enqueueAction([=, this] { addPositionConstraint(a, b, distance); });
			return;
		}

		if (a == b)
			return;

		WEIRD_ASSERT(a < m_allocated && b < m_allocated, "addPositionConstraint called with invalid simulation id");
		WEIRD_ASSERT(!std::isnan(distance) && distance >= 0.0f,
					 "addPositionConstraint called with negative or NaN distance");

		std::lock_guard<std::mutex> lock(m_structuralMutex);
		m_distanceConstraints.emplace_back(a, b, distance, 1.0f);
	}

	void Simulation2D::addGravitationalConstraint(SimulationID a, SimulationID b, float gravity)
	{
		if (!isPhysicsExecutionContext())
		{
			enqueueAction([=, this] { addGravitationalConstraint(a, b, gravity); });
			return;
		}

		if (a == b)
			return;

		std::lock_guard<std::mutex> lock(m_structuralMutex);
		m_gravitationalConstraints.emplace_back(a, b, gravity);
	}

	bool Simulation2D::setDistanceConstraintDistance(SimulationID a, SimulationID b, float distance)
	{
		if (!isPhysicsExecutionContext())
		{
			bool result = false;
			executeSynchronous([&] { result = setDistanceConstraintDistance(a, b, distance); });
			return result;
		}

		if (a == b)
			return false;

		std::lock_guard<std::mutex> lock(m_structuralMutex);
		for (auto& constraint : m_distanceConstraints)
		{
			bool sameDirection = (constraint.A == static_cast<int>(a) && constraint.B == static_cast<int>(b));
			bool reverseDirection = (constraint.A == static_cast<int>(b) && constraint.B == static_cast<int>(a));
			if (sameDirection || reverseDirection)
			{
				constraint.Distance = distance;
				return true;
			}
		}

		return false;
	}

	bool Simulation2D::removeDistanceConstraint(SimulationID a, SimulationID b)
	{
		if (!isPhysicsExecutionContext())
		{
			bool result = false;
			executeSynchronous([&] { result = removeDistanceConstraint(a, b); });
			return result;
		}

		if (a == b)
			return false;

		std::lock_guard<std::mutex> lock(m_structuralMutex);

		size_t previousSize = m_distanceConstraints.size();
		m_distanceConstraints.erase(std::remove_if(m_distanceConstraints.begin(), m_distanceConstraints.end(),
												   [a, b](const DistanceConstraint& constraint)
												   {
													   bool sameDirection = (constraint.A == static_cast<int>(a) &&
																			 constraint.B == static_cast<int>(b));
													   bool reverseDirection = (constraint.A == static_cast<int>(b) &&
																				constraint.B == static_cast<int>(a));
													   return sameDirection || reverseDirection;
												   }),
									m_distanceConstraints.end());

		return previousSize != m_distanceConstraints.size();
	}

	void Simulation2D::setBodyType(SimulationID id, BodyType type)
	{
		WEIRD_ASSERT(id < m_allocated, "setBodyType called with invalid simulation id");
		enqueueCommand({PhysicsCommandType::SetBodyType, id, vec2(0.0f), static_cast<float>(type)});
	}

	BodyType Simulation2D::getBodyType(SimulationID id)
	{
		WEIRD_ASSERT(id < m_allocated, "getBodyType called with invalid simulation id");
		if (!isPhysicsExecutionContext())
		{
			BodyType result = BodyType::Dynamic;
			executeSynchronous([&] { result = getBodyType(id); });
			return result;
		}

		std::lock_guard<std::mutex> lock(m_structuralMutex);
		return m_bodyType[id];
	}

	void Simulation2D::fix(SimulationID id)
	{
		setBodyType(id, BodyType::Fixed);
	}

	void Simulation2D::unFix(SimulationID id)
	{
		setBodyType(id, BodyType::Dynamic);
	}

	bool Simulation2D::isFixed(SimulationID id)
	{
		return getBodyType(id) == BodyType::Fixed;
	}

	bool Simulation2D::isKinematic(SimulationID id)
	{
		return getBodyType(id) == BodyType::Kinematic;
	}

	void Simulation2D::enableCollision(SimulationID id)
	{
		enqueueCommand({PhysicsCommandType::EnableCollision, id});
	}

	void Simulation2D::disableCollision(SimulationID id)
	{
		enqueueCommand({PhysicsCommandType::DisableCollision, id});
	}

	void Simulation2D::setCollisionEnabled(SimulationID id, bool enabled)
	{
		if (enabled)
			enableCollision(id);
		else
			disableCollision(id);
	}

	bool Simulation2D::isCollisionEnabled(SimulationID id)
	{
		if (!isPhysicsExecutionContext())
		{
			bool result = false;
			executeSynchronous([&] { result = isCollisionEnabled(id); });
			return result;
		}

		if (id >= m_allocated)
			return false;
		return m_collisionEnabled[id] != 0;
	}

	void Simulation2D::enableShapeCollision(SimulationID id)
	{
		enqueueCommand({PhysicsCommandType::EnableShapeCollision, id});
	}

	void Simulation2D::disableShapeCollision(SimulationID id)
	{
		enqueueCommand({PhysicsCommandType::DisableShapeCollision, id});
	}

	void Simulation2D::setShapeCollisionEnabled(SimulationID id, bool enabled)
	{
		if (enabled)
			enableShapeCollision(id);
		else
			disableShapeCollision(id);
	}

	bool Simulation2D::isShapeCollisionEnabled(SimulationID id)
	{
		if (!isPhysicsExecutionContext())
		{
			bool result = false;
			executeSynchronous([&] { result = isShapeCollisionEnabled(id); });
			return result;
		}

		if (id >= m_allocated)
			return false;
		return m_shapeCollisionEnabled[id] != 0;
	}

	// Safe from any thread (main thread, or physics callbacks while the
	// physics thread runs). Prefer copyReadBuffers() when reading many
	// bodies at once on the main thread.
	vec2 Simulation2D::getPosition(SimulationID entity)
	{
		std::lock_guard<std::mutex> lock(m_readMutex);
		return m_positionsRead[entity];
	}

	void Simulation2D::setPosition(SimulationID id, vec2 pos)
	{
		WEIRD_ASSERT(id < m_allocated, "setPosition called with invalid simulation id");
		WEIRD_ASSERT(!std::isnan(pos.x) && !std::isnan(pos.y), "setPosition called with NaN coordinates");

		enqueueCommand({PhysicsCommandType::SetPosition, id, pos});
		if (!isPhysicsExecutionContext())
		{
			std::lock_guard<std::mutex> readLock(m_readMutex);
			m_positionsRead[id] = pos;
		}
	}

	// Safe from any thread (main thread, or physics callbacks while the
	// physics thread runs). Prefer copyReadBuffers() when reading many
	// bodies at once on the main thread.
	vec2 Simulation2D::getVelocity(SimulationID id)
	{
		std::lock_guard<std::mutex> lock(m_readMutex);
		return m_velocitiesRead[id];
	}

	void Simulation2D::setVelocity(SimulationID id, vec2 vel)
	{
		WEIRD_ASSERT(id < m_allocated, "setVelocity called with invalid simulation id");
		WEIRD_ASSERT(!std::isnan(vel.x) && !std::isnan(vel.y), "setVelocity called with NaN velocity");

		enqueueCommand({PhysicsCommandType::SetVelocity, id, vel});
		if (!isPhysicsExecutionContext())
		{
			std::lock_guard<std::mutex> readLock(m_readMutex);
			m_velocitiesRead[id] = vel;
		}
	}

	void Simulation2D::copyReadBuffers(ReadBufferSnapshot& snapshot)
	{
		// Reading the published buffers while physics is executing would race
		// against the read-buffer swap that happens at the end of every step.
		WEIRD_ASSERT(!isPhysicsExecutionContext(), "copyReadBuffers() may not be called from physics execution "
												   "(onPhysicsStep/onCollision/onShapeCollision). "
												   "Use simulation.getPhysicsPosition()/getPhysicsVelocity() instead.");

		std::lock_guard<std::mutex> lock(m_readMutex);

		// Copy every allocated slot, not just the active bodies: bodies
		// created this frame may still be pending activation, and readback
		// must be able to look up their reserved IDs.
		size_t count = m_allocated;
		if (snapshot.positions.size() < count)
			snapshot.positions.resize(count);
		if (snapshot.velocities.size() < count)
			snapshot.velocities.resize(count);

		std::copy(m_positionsRead, m_positionsRead + count, snapshot.positions.begin());
		std::copy(m_velocitiesRead, m_velocitiesRead + count, snapshot.velocities.begin());
	}

	bool Simulation2D::isPhysicsExecutionContext()
	{
		return g_inPhysicsExecution;
	}

	vec2 Simulation2D::getPhysicsPosition(SimulationID id) const
	{
		WEIRD_ASSERT(isPhysicsExecutionContext(), "getPhysicsPosition() may only be called from physics execution "
												  "(onPhysicsStep/onCollision/onShapeCollision callbacks). "
												  "Use simulation.getPosition() from the main thread instead.");

		return m_positions[id];
	}

	vec2 Simulation2D::getPhysicsVelocity(SimulationID id) const
	{
		WEIRD_ASSERT(isPhysicsExecutionContext(), "getPhysicsVelocity() may only be called from physics execution "
												  "(onPhysicsStep/onCollision/onShapeCollision callbacks). "
												  "Use simulation.getVelocity() from the main thread instead.");

		return m_velocities[id];
	}

	void Simulation2D::setMass(SimulationID id, float mass)
	{
		WEIRD_ASSERT(id < m_allocated, "setMass called with invalid simulation id");
		WEIRD_ASSERT(!std::isnan(mass) && mass > 0.0f, "setMass called with non-positive or NaN mass");

		PhysicsCommand cmd = {PhysicsCommandType::SetMass, id};
		cmd.floatData = mass;

		enqueueCommand(std::move(cmd));
	}

	void Simulation2D::setSDFs(std::vector<std::shared_ptr<IMathExpression>>& sdfs)
	{
		std::lock_guard<std::mutex> lock(m_shapeUpdateMutex);
		m_sdfs = std::make_shared<std::vector<std::shared_ptr<IMathExpression>>>(sdfs);
	}

	void Simulation2D::sortShapes()
	{
		std::sort(m_objects.begin(), m_objects.end(),
				  [](const DistanceFieldObject2D& a, const DistanceFieldObject2D& b)
				  {
					  if (a.layer != b.layer)
						  return a.layer < b.layer;
					  if (a.order != b.order)
						  return a.order < b.order;
					  return a.insertionSeq < b.insertionSeq;
				  });

		m_entityToObjectsIdx.clear();
		for (size_t i = 0; i < m_objects.size(); ++i)
		{
			m_entityToObjectsIdx[m_objects[i].owner] = static_cast<uint16_t>(i);
		}
	}

	void Simulation2D::internalUpdateShape(Entity owner, Shape& shape)
	{
		if (!shape.hasCollisions)
		{
			internalRemoveShape(owner, shape);
			return;
		}

		WEIRD_ASSERT(!m_sdfs || shape.distanceFieldId < DefaultShapes::COUNT_2D ||
						 shape.distanceFieldId < m_sdfs->size(),
					 "Shape registered with unregistered distanceFieldId");

		auto it = m_entityToObjectsIdx.find(owner);
		const uint64_t seq =
			(it != m_entityToObjectsIdx.end()) ? m_objects[it->second].insertionSeq : m_nextShapeInsertionSeq++;

		DistanceFieldObject2D sdf(owner, shape.distanceFieldId, shape.combination, shape.layer, shape.order, seq,
								  shape.parameters, shape.smoothFactor);
		const auto builtins = Scene::getBuiltinSDFs();
		const bool isCanonicalBuiltin =
			shape.distanceFieldId < DefaultShapes::COUNT_2D &&
			(!m_sdfs || m_sdfs->empty() ||
			 (shape.distanceFieldId < m_sdfs->size() && shape.distanceFieldId < builtins.size() &&
			  builtins[shape.distanceFieldId] != nullptr &&
			  (*m_sdfs)[shape.distanceFieldId].get() == builtins[shape.distanceFieldId].get()));
		if (isCanonicalBuiltin)
		{
			vec4 meta{0.0f};
			Shape2D::packInstance(shape.distanceFieldId, shape.combination, shape.layer, shape.material,
								  shape.smoothFactor, shape.parameters, meta, sdf.packedP0, sdf.packedP1);
			const uint32_t packed0 = static_cast<uint32_t>(meta.x + 0.5f);
			sdf.gpuShapeId = static_cast<uint16_t>(packed0 & 0xFFFFu);
			sdf.packedFlags = packed0 >> 19u;
			sdf.packedOutline = meta.w;
		}

		if (it != m_entityToObjectsIdx.end())
		{
			auto id = it->second;
			const bool sortKeyChanged = (m_objects[id].layer != sdf.layer || m_objects[id].order != sdf.order);
			m_objects[id] = sdf;
			if (sortKeyChanged)
			{
				sortShapes();
			}
		}
		else
		{
			m_objects.push_back(sdf);
			m_entityToObjectsIdx[owner] = static_cast<uint16_t>(m_objects.size() - 1);
			if (m_objects.size() > 1)
			{
				sortShapes();
			}
		}
	}

	void Simulation2D::internalRemoveShape(Entity owner, Shape& shape)
	{
		if (m_objects.empty())
		{
			return;
		}

		auto it = m_entityToObjectsIdx.find(owner);
		if (it == m_entityToObjectsIdx.end())
		{
			return;
		}

		auto idx = it->second;
		m_objects.erase(m_objects.begin() + idx);
		m_entityToObjectsIdx.erase(it);
		for (size_t i = idx; i < m_objects.size(); ++i)
		{
			m_entityToObjectsIdx[m_objects[i].owner] = static_cast<uint16_t>(i);
		}
	}

	void Simulation2D::updateShape(Entity owner, Shape& shape)
	{
		std::lock_guard<std::mutex> lock(m_shapeUpdateMutex);
		m_pendingShapeUpdates.push_back({false, owner, shape});
	}

	void Simulation2D::removeShape(Entity owner, Shape& shape)
	{
		std::lock_guard<std::mutex> lock(m_shapeUpdateMutex);
		m_pendingShapeUpdates.push_back({true, owner, shape});
	}

	SimulationID Simulation2D::raycast(vec2 pos)
	{
		std::scoped_lock lock(m_readMutex, m_userDataMutex);
		const vec2* positions = isPhysicsExecutionContext() ? m_positions : m_positionsRead;
		for (size_t i = 0; i < m_size; i++)
		{
			if (!m_bodyActive[i])
				continue;
			vec2 ij = pos - positions[i];

			float distanceSquared = (ij.x * ij.x) + (ij.y * ij.y);

			if (distanceSquared < m_radious * m_radious)
			{
				return static_cast<SimulationID>(i);
			}
		}

		return INVALID_SIMULATION_ID;
	}

	void Simulation2D::runSimulationThread()
	{
		while (m_simulating)
		{
			process();
			std::unique_lock<std::mutex> lock(m_commandMutex);
			m_commandReady.wait(lock,
								[this]
								{
									bool hasReadyPending =
										!m_batchingCommands
											? !m_pendingCommands.empty()
											: std::any_of(m_pendingCommands.begin(), m_pendingCommands.end(),
														  [](const auto& cmd)
														  { return cmd.type == PhysicsCommandType::Action; });
									return !m_simulating || !m_internalCommands.empty() || hasReadyPending ||
										   m_simulationDelay >= m_fixedDeltaTime;
								});
		}
	}

	Simulation2D::SnapshotSettings Simulation2D::captureSnapshotSettings()
	{
		SnapshotSettings settings;
		executeSynchronous(
			[&]
			{
				settings.gravity = m_gravity.load(std::memory_order_relaxed);
				settings.damping = m_damping.load(std::memory_order_relaxed);
				settings.friction = m_contactFriction.load(std::memory_order_relaxed);
				settings.paused = m_isPaused;
				settings.attractionEnabled = m_attracttionEnabled;
				settings.repulsionEnabled = m_repulsionEnabled;
				settings.liftEnabled = m_liftEnabled;
			});
		return settings;
	}

	void Simulation2D::restoreSnapshotSettings(const SnapshotSettings& settings)
	{
		executeSynchronous(
			[this, settings]
			{
				m_gravity.store(settings.gravity, std::memory_order_relaxed);
				m_damping.store(settings.damping, std::memory_order_relaxed);
				m_contactFriction.store(settings.friction, std::memory_order_relaxed);
				m_attracttionEnabled = settings.attractionEnabled;
				m_repulsionEnabled = settings.repulsionEnabled;
				m_liftEnabled = settings.liftEnabled;
				m_isPaused = settings.paused;
			});
	}

	void Simulation2D::resetBodiesAndShapes()
	{
		executeSynchronous(
			[this]
			{
				std::scoped_lock lock(m_structuralMutex, m_externalForcesMutex, m_fixMutex, m_readMutex,
									  m_userDataMutex);
				for (size_t i = 0; i < m_allocated; ++i)
				{
					delete m_userData[i];
					m_userData[i] = nullptr;
					m_bodyActive[i] = 0;
				}
				m_allocated = 0;
				m_size = 0;
				m_activeSize = 0;
				m_fixedObjects.clear();
				m_distanceConstraints.clear();
				m_gravitationalConstraints.clear();
				m_objects.clear();
				m_entityToObjectsIdx.clear();
				m_nextShapeInsertionSeq = 0;
				m_pendingShapeUpdates.clear();
			});
	}

	void Simulation2D::allocateBodiesUpTo(size_t count)
	{
		if (count > m_maxSize)
			count = m_maxSize;
		if (count <= m_allocated.load())
			return;

		{
			std::lock_guard<std::mutex> lock(m_readMutex);
			for (size_t id = m_allocated.load(); id < count; ++id)
			{
				m_positionsRead[id] = vec2(0.0f);
				m_positionsAux[id] = vec2(0.0f);
				m_velocitiesRead[id] = vec2(0.0f);
				m_velocitiesAux[id] = vec2(0.0f);
			}
		}

		m_allocated = count;

		executeSynchronous(
			[this, count]
			{
				for (size_t id = 0; id < count; ++id)
				{
					m_positions[id] = vec2(0.0f);
					m_previousPositions[id] = vec2(0.0f);
					m_velocities[id] = vec2(0.0f);
					m_forces[id] = vec2(0.0f);
					m_impulses[id] = vec2(0.0f);
					m_continuousForcesRead[id] = vec2(0.0f);
					m_continuousForcesWrite[id] = vec2(0.0f);
					m_mass[id] = 1.0f;
					m_invMass[id] = 1.0f;
					m_bodyType[id] = BodyType::Dynamic;
					m_collisionMap[id] = false;
					m_collisionEnabled[id] = 1;
					m_shapeCollisionEnabled[id] = 1;
					m_bodyActive[id] = 0;
				}
				m_size = count;
				m_activeSize = 0;
			});
	}

} // namespace WeirdEngine
