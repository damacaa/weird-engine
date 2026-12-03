#include "ImageScene.h"
#include "TestHarness.h"
#include "weird-physics/components/Spring.h"

#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

using namespace WeirdEngine;
using WeirdTests::require;

namespace First
{
	struct Value
	{
		int number = 0;
	};
	struct State
	{
		int number = 0;
	};
	struct Global
	{
		int number = 0;
	};
} // namespace First

namespace Second
{
	struct Value
	{
		int number = 0;
	};
	struct State
	{
		int number = 0;
	};
	struct Global
	{
		int number = 0;
	};
} // namespace Second

namespace
{
	struct OwningState
	{
		std::string name;
		std::vector<int> values;
	};

	static_assert(!is_snapshot_serializable_v<OwningState>);
	static_assert(!is_snapshot_serializable_v<std::mutex>);
	static_assert(!is_snapshot_serializable_v<int*>);
	static_assert(!is_snapshot_serializable_v<ImageSceneNamespace::State>);
	static_assert(is_snapshot_serializable_v<Transform>);
	static_assert(is_snapshot_serializable_v<RigidBody2D>);
	static_assert(is_snapshot_serializable_v<ECS::Camera>);

	void testUnsupportedTypes()
	{
		Registry supported;
		const Entity entity = supported.createEntity();
		supported.addComponent<First::Value>(entity).number = 7;
		std::stringstream saved;
		require(supported.serializeSnapshot(saved), "Value components must support snapshots.");

		Registry unsupported;
		const Entity existing = unsupported.createEntity();
		unsupported.addComponent<First::Value>(existing).number = 19;
		unsupported.emplaceState<ImageSceneNamespace::State>();
		std::stringstream rejected;
		require(!unsupported.serializeSnapshot(rejected), "Image state must not be written as raw bytes.");
		require(rejected.str().empty(), "Unsupported snapshots must not write partial data.");
		require(!unsupported.deserializeSnapshot(saved), "Unsupported state must reject snapshot restoration.");
		require(unsupported.getComponent<First::Value>(existing).number == 19,
				"Unsupported loads must retain live data.");

		Registry components;
		components.addComponent<OwningState>(components.createEntity());
		require(!components.canSerializeSnapshot(), "Owning components must reject raw snapshots.");
	}

	void testTypeIdentity()
	{
		Registry source;
		const Entity entity = source.createEntity();
		source.addComponent<First::Value>(entity).number = 11;
		source.addComponent<Second::Value>(entity).number = 22;
		source.emplaceState<First::State>().number = 111;
		source.emplaceState<Second::State>().number = 222;
		std::stringstream saved;
		require(source.serializeSnapshot(saved), "The namespace test must save.");

		Registry restored;
		restored.registerComponent<Second::Value>();
		restored.registerComponent<First::Value>();
		restored.emplaceState<Second::State>();
		restored.emplaceState<First::State>();
		require(restored.deserializeSnapshot(saved), "The namespace test must load.");
		require(restored.getComponent<First::Value>(entity).number == 11, "First::Value must remain distinct.");
		require(restored.getComponent<Second::Value>(entity).number == 22, "Second::Value must remain distinct.");
		require(restored.getState<First::State>()->number == 111, "First::State must remain distinct.");
		require(restored.getState<Second::State>()->number == 222, "Second::State must remain distinct.");
	}

	void testDeferredDestruction()
	{
		Registry registry;
		const Entity removed = registry.createEntity();
		const Entity retained = registry.createEntity();
		registry.addComponent<First::Value>(removed).number = 1;
		registry.addComponent<First::Value>(retained).number = 2;
		registry.destroyEntity(removed);
		registry.destroyEntity(removed);
		registry.destroyEntity(Entity{99});
		std::stringstream saved;
		require(registry.serializeSnapshot(saved), "Pending deletions must permit saving.");
		require(!registry.hasComponent<First::Value>(removed), "Saving must finish deferred deletions.");
		require(registry.deserializeSnapshot(saved), "The deletion test must load.");
		require(!registry.hasComponent<First::Value>(removed), "Deleted components must not return.");
		require(registry.getComponent<First::Value>(retained).number == 2, "Other components must survive compaction.");
		registry.destroyEntity(removed);
		registry.freeRemovedComponents();
		const Entity reused = registry.createEntity();
		const Entity next = registry.createEntity();
		require(reused == removed && next != reused, "Each deleted ID must be released only once.");
		registry.addComponent<First::Value>(reused);
		registry.destroyEntity(reused);
		registry.destroyEntity(reused);
		registry.freeRemovedComponents();
		require(registry.createEntity() == reused, "A reused entity must support later destruction.");
		require(registry.createEntity() != reused, "Later destruction must also release the ID only once.");
	}

	void testDamagedSnapshots()
	{
		// 1. Truncated snapshot tests
		{
			Registry source;
			const Entity e = source.createEntity();
			source.addComponent<First::Value>(e).number = 42;
			source.emplaceState<First::State>().number = 100;
			std::stringstream fullSaved;
			require(source.serializeSnapshot(fullSaved), "Valid snapshot serialization must succeed.");
			const std::string validBytes = fullSaved.str();

			const size_t lengths[] = {0, 4, 8, 16, 24, validBytes.size() / 2, validBytes.size() - 1};
			for (size_t len : lengths)
			{
				Registry target;
				const Entity liveEnt = target.createEntity();
				target.addComponent<First::Value>(liveEnt).number = 999;

				std::stringstream truncated(validBytes.substr(0, len));
				require(!target.deserializeSnapshot(truncated), "Truncated snapshot must fail to load.");
				require(target.getComponent<First::Value>(liveEnt).number == 999,
						"Failed snapshot load must not wipe live scene.");
			}
		}

		// 2. Out-of-bounds entityCount (> MAX_ENTITIES)
		{
			std::stringstream bad;
			uint32_t magic = Registry::SNAPSHOT_MAGIC;
			uint32_t version = Registry::SNAPSHOT_VERSION;
			double simTime = 0.0;
			uint32_t entityCount = MAX_ENTITIES.id + 50;
			uint32_t freeCount = 0;
			uint32_t managerCount = 0;
			uint32_t stateCount = 0;
			bad.write(reinterpret_cast<char*>(&magic), 4);
			bad.write(reinterpret_cast<char*>(&version), 4);
			bad.write(reinterpret_cast<char*>(&simTime), 8);
			bad.write(reinterpret_cast<char*>(&entityCount), 4);
			bad.write(reinterpret_cast<char*>(&freeCount), 4);
			bad.write(reinterpret_cast<char*>(&managerCount), 4);
			bad.write(reinterpret_cast<char*>(&stateCount), 4);

			Registry reg;
			const Entity live = reg.createEntity();
			reg.addComponent<First::Value>(live).number = 77;
			require(!reg.deserializeSnapshot(bad), "Oversized entityCount must reject load.");
			require(reg.getComponent<First::Value>(live).number == 77, "Scene must be preserved on reject.");
		}

		// 3. Out-of-bounds free entity (> entityCount or >= MAX_ENTITIES)
		{
			std::stringstream bad;
			uint32_t magic = Registry::SNAPSHOT_MAGIC;
			uint32_t version = Registry::SNAPSHOT_VERSION;
			double simTime = 0.0;
			uint32_t entityCount = 5;
			uint32_t freeCount = 1;
			uint32_t fe = 100;
			uint32_t managerCount = 0;
			uint32_t stateCount = 0;
			bad.write(reinterpret_cast<char*>(&magic), 4);
			bad.write(reinterpret_cast<char*>(&version), 4);
			bad.write(reinterpret_cast<char*>(&simTime), 8);
			bad.write(reinterpret_cast<char*>(&entityCount), 4);
			bad.write(reinterpret_cast<char*>(&freeCount), 4);
			bad.write(reinterpret_cast<char*>(&fe), 4);
			bad.write(reinterpret_cast<char*>(&managerCount), 4);
			bad.write(reinterpret_cast<char*>(&stateCount), 4);

			Registry reg;
			const Entity live = reg.createEntity();
			reg.addComponent<First::Value>(live).number = 88;
			require(!reg.deserializeSnapshot(bad), "Oversized free entity must reject load without throwing.");
			require(reg.getComponent<First::Value>(live).number == 88, "Scene must be preserved on reject.");
		}

		// 4. Duplicate free entity ID
		{
			std::stringstream bad;
			uint32_t magic = Registry::SNAPSHOT_MAGIC;
			uint32_t version = Registry::SNAPSHOT_VERSION;
			double simTime = 0.0;
			uint32_t entityCount = 5;
			uint32_t freeCount = 2;
			uint32_t fe1 = 2;
			uint32_t fe2 = 2;
			uint32_t managerCount = 0;
			uint32_t stateCount = 0;
			bad.write(reinterpret_cast<char*>(&magic), 4);
			bad.write(reinterpret_cast<char*>(&version), 4);
			bad.write(reinterpret_cast<char*>(&simTime), 8);
			bad.write(reinterpret_cast<char*>(&entityCount), 4);
			bad.write(reinterpret_cast<char*>(&freeCount), 4);
			bad.write(reinterpret_cast<char*>(&fe1), 4);
			bad.write(reinterpret_cast<char*>(&fe2), 4);
			bad.write(reinterpret_cast<char*>(&managerCount), 4);
			bad.write(reinterpret_cast<char*>(&stateCount), 4);

			Registry reg;
			require(!reg.deserializeSnapshot(bad), "Duplicate free entity ID must reject load.");
		}

		// 5. Capped nameLen (> 1024)
		{
			std::stringstream bad;
			uint32_t magic = Registry::SNAPSHOT_MAGIC;
			uint32_t version = Registry::SNAPSHOT_VERSION;
			double simTime = 0.0;
			uint32_t entityCount = 1;
			uint32_t freeCount = 0;
			uint32_t managerCount = 1;
			uint32_t nameLen = 1000000;
			bad.write(reinterpret_cast<char*>(&magic), 4);
			bad.write(reinterpret_cast<char*>(&version), 4);
			bad.write(reinterpret_cast<char*>(&simTime), 8);
			bad.write(reinterpret_cast<char*>(&entityCount), 4);
			bad.write(reinterpret_cast<char*>(&freeCount), 4);
			bad.write(reinterpret_cast<char*>(&managerCount), 4);
			bad.write(reinterpret_cast<char*>(&nameLen), 4);

			Registry reg;
			require(!reg.deserializeSnapshot(bad), "Excessive name length must reject load immediately.");
		}

		// 6. Out-of-bounds entityId in component data
		{
			std::stringstream bad;
			uint32_t magic = Registry::SNAPSHOT_MAGIC;
			uint32_t version = Registry::SNAPSHOT_VERSION;
			double simTime = 0.0;
			uint32_t entityCount = 2;
			uint32_t freeCount = 0;
			uint32_t managerCount = 1;
			std::string compName = "First::Value";
			uint32_t nameLen = static_cast<uint32_t>(compName.size());
			uint32_t count = 1;
			uint32_t elemSize = sizeof(First::Value);
			uint32_t badEntityId = MAX_ENTITIES.id + 10;
			First::Value val{123};

			bad.write(reinterpret_cast<char*>(&magic), 4);
			bad.write(reinterpret_cast<char*>(&version), 4);
			bad.write(reinterpret_cast<char*>(&simTime), 8);
			bad.write(reinterpret_cast<char*>(&entityCount), 4);
			bad.write(reinterpret_cast<char*>(&freeCount), 4);
			bad.write(reinterpret_cast<char*>(&managerCount), 4);
			bad.write(reinterpret_cast<char*>(&nameLen), 4);
			bad.write(compName.data(), nameLen);
			bad.write(reinterpret_cast<char*>(&count), 4);
			bad.write(reinterpret_cast<char*>(&elemSize), 4);
			bad.write(reinterpret_cast<char*>(&badEntityId), 4);
			bad.write(reinterpret_cast<char*>(&val), sizeof(val));
			uint32_t stateCount = 0;
			bad.write(reinterpret_cast<char*>(&stateCount), 4);

			Registry reg;
			reg.registerComponent<First::Value>();
			const Entity live = reg.createEntity();
			reg.addComponent<First::Value>(live).number = 55;
			require(!reg.deserializeSnapshot(bad), "Out-of-bounds entityId in component must reject load.");
			require(reg.getComponent<First::Value>(live).number == 55, "Live data must be preserved on reject.");
		}

		// 7. Component size mismatch rejected without half-wiped registry
		{
			std::stringstream bad;
			uint32_t magic = Registry::SNAPSHOT_MAGIC;
			uint32_t version = Registry::SNAPSHOT_VERSION;
			double simTime = 0.0;
			uint32_t entityCount = 1;
			uint32_t freeCount = 0;
			uint32_t managerCount = 1;
			std::string compName = "First::Value";
			uint32_t nameLen = static_cast<uint32_t>(compName.size());
			uint32_t count = 1;
			uint32_t wrongElemSize = sizeof(First::Value) + 16;
			bad.write(reinterpret_cast<char*>(&magic), 4);
			bad.write(reinterpret_cast<char*>(&version), 4);
			bad.write(reinterpret_cast<char*>(&simTime), 8);
			bad.write(reinterpret_cast<char*>(&entityCount), 4);
			bad.write(reinterpret_cast<char*>(&freeCount), 4);
			bad.write(reinterpret_cast<char*>(&managerCount), 4);
			bad.write(reinterpret_cast<char*>(&nameLen), 4);
			bad.write(compName.data(), nameLen);
			bad.write(reinterpret_cast<char*>(&count), 4);
			bad.write(reinterpret_cast<char*>(&wrongElemSize), 4);
			std::vector<char> dummyPayload(count * (sizeof(uint32_t) + wrongElemSize), 0);
			bad.write(dummyPayload.data(), dummyPayload.size());
			uint32_t stateCount = 0;
			bad.write(reinterpret_cast<char*>(&stateCount), 4);

			Registry reg;
			reg.registerComponent<First::Value>();
			const Entity live = reg.createEntity();
			reg.addComponent<First::Value>(live).number = 1234;
			require(!reg.deserializeSnapshot(bad), "Size mismatch must report false from deserializeSnapshot.");
			require(reg.getComponent<First::Value>(live).number == 1234,
					"Size mismatch must retain live data and not leave scene half-wiped.");
		}

		// 8. 32-bit arithmetic overflow in skip path
		{
			std::stringstream bad;
			uint32_t magic = Registry::SNAPSHOT_MAGIC;
			uint32_t version = Registry::SNAPSHOT_VERSION;
			double simTime = 0.0;
			uint32_t entityCount = 1;
			uint32_t freeCount = 0;
			uint32_t managerCount = 1;
			std::string compName = "Unregistered::Component";
			uint32_t nameLen = static_cast<uint32_t>(compName.size());
			uint32_t count = 100000;
			uint32_t elemSize = 50000; // count * (4 + elemSize) overflows 32-bit uint
			bad.write(reinterpret_cast<char*>(&magic), 4);
			bad.write(reinterpret_cast<char*>(&version), 4);
			bad.write(reinterpret_cast<char*>(&simTime), 8);
			bad.write(reinterpret_cast<char*>(&entityCount), 4);
			bad.write(reinterpret_cast<char*>(&freeCount), 4);
			bad.write(reinterpret_cast<char*>(&managerCount), 4);
			bad.write(reinterpret_cast<char*>(&nameLen), 4);
			bad.write(compName.data(), nameLen);
			bad.write(reinterpret_cast<char*>(&count), 4);
			bad.write(reinterpret_cast<char*>(&elemSize), 4);

			Registry reg;
			require(!reg.deserializeSnapshot(bad), "Overflowing skip path on truncated stream must reject load.");
		}
	}

	void testDeterministicSnapshots()
	{
		std::stringstream stream1;
		{
			Registry reg1;
			const Entity e = reg1.createEntity();
			auto& rb = reg1.addComponent<RigidBody2D>(e);
			rb.mass = 5.0f;
			rb.velocity = glm::vec2(1.0f, -2.0f);
			rb.isFixed = false;
			rb.enableCollision = true;
			rb.enableShapeCollision = false;

			auto& sp = reg1.addComponent<Spring>(e);
			sp.entityA = e;
			sp.stiffness = 2.5f;
			sp.restDistance = 3.0f;

			require(reg1.serializeSnapshot(stream1), "Registry 1 snapshot must save.");
		}

		std::stringstream stream2;
		{
			Registry reg2;
			const Entity e = reg2.createEntity();
			alignas(RigidBody2D) char dirtyBytes[sizeof(RigidBody2D)];
			std::memset(dirtyBytes, 0xAA, sizeof(RigidBody2D));
			auto* dirtyRb = reinterpret_cast<RigidBody2D*>(dirtyBytes);
			dirtyRb->simulationId = INVALID_SIMULATION_ID;
			dirtyRb->mass = 5.0f;
			dirtyRb->velocity = glm::vec2(1.0f, -2.0f);
			dirtyRb->pendingImpulseForce = glm::vec2(0.0f, 0.0f);
			dirtyRb->pendingContinuousForce = glm::vec2(0.0f, 0.0f);
			dirtyRb->type = BodyType::Dynamic;
			dirtyRb->isFixed = false;
			dirtyRb->enableCollision = true;
			dirtyRb->enableShapeCollision = false;

			reg2.addComponent<RigidBody2D>(e) = *dirtyRb;

			alignas(Spring) char dirtySpring[sizeof(Spring)];
			std::memset(dirtySpring, 0xBB, sizeof(Spring));
			auto* spDirty = reinterpret_cast<Spring*>(dirtySpring);
			spDirty->entityA = e;
			spDirty->entityB = INVALID_ENTITY;
			spDirty->stiffness = 2.5f;
			spDirty->restDistance = 3.0f;

			reg2.addComponent<Spring>(e) = *spDirty;

			require(reg2.serializeSnapshot(stream2), "Registry 2 snapshot must save.");
		}

		require(stream1.str().size() == stream2.str().size(), "Snapshot sizes must match.");
		require(stream1.str() == stream2.str(), "Snapshots of identical state must match byte-for-byte.");
	}

	struct ScopedGlobalStateReset
	{
		ScopedGlobalStateReset()
		{
			SceneManager::getInstance().resetGlobalStates();
		}

		~ScopedGlobalStateReset()
		{
			SceneManager::getInstance().resetGlobalStates();
		}
	};

	struct TestProgressGlobal
	{
		int level = 1;
		int hits = 0;
		float energy = 0.0f;
	};

	struct TestLaunchConfig
	{
		bool mobileMode = false;
		int width = 800;
		int height = 600;
	};

	struct TestMultiArgGlobal
	{
		int a = 0;
		int b = 0;

		TestMultiArgGlobal(int first, int second)
			: a(first)
			, b(second)
		{
		}
	};

	struct NonCopyableGlobal
	{
		int value = 0;

		explicit NonCopyableGlobal(int v)
			: value(v)
		{
		}

		NonCopyableGlobal(const NonCopyableGlobal&) = delete;
		NonCopyableGlobal& operator=(const NonCopyableGlobal&) = delete;
		NonCopyableGlobal(NonCopyableGlobal&&) = delete;
		NonCopyableGlobal& operator=(NonCopyableGlobal&&) = delete;
	};

	struct LifoFirst
	{
		std::vector<int>* log = nullptr;
		~LifoFirst()
		{
			if (log)
				log->push_back(1);
		}
	};

	struct LifoSecond
	{
		std::vector<int>* log = nullptr;
		~LifoSecond()
		{
			if (log)
				log->push_back(2);
		}
	};

	struct ExtraSnapshotGlobal
	{
		int secret = 0;
	};

	template <typename Reg, typename T>
	concept RegistryCanEmplaceGlobal = requires(Reg& r) { r.template emplaceGlobalState<T>(); };
	template <typename Reg, typename T>
	concept RegistryCanRegisterGlobal = requires(Reg& r) { r.template registerGlobalState<T>(); };
	template <typename Reg, typename T>
	concept RegistryCanRemoveGlobal = requires(Reg& r) { r.template removeGlobalState<T>(); };

	static_assert(!RegistryCanEmplaceGlobal<Registry, TestProgressGlobal>,
				  "Scenes must not be able to emplace global state.");
	static_assert(!RegistryCanRegisterGlobal<Registry, TestProgressGlobal>,
				  "Scenes must not be able to register global state.");
	static_assert(!RegistryCanRemoveGlobal<Registry, TestProgressGlobal>,
				  "Scenes must not be able to remove global state.");

	void testGlobalStateRegistrationAndAccess()
	{
		std::vector<int> destructionLog;
		{
			ScopedGlobalStateReset resetGuard;
			auto& manager = SceneManager::getInstance();
			PhysicsSettings settings;
			settings.runSimulationInThread = false;
			manager.setPhysicsSettings(settings);

			require(!manager.areGlobalStatesLocked(), "Global state registration must start unlocked.");

			// Default-constructed registration
			auto& defaultProgress = manager.registerGlobalState<TestProgressGlobal>();
			require(defaultProgress.level == 1 && defaultProgress.hits == 0,
					"Default-constructed global state must use default member initializers.");

			// C++20 designated-initializer registration (replaces before lock)
			manager.registerGlobalState<TestProgressGlobal>({.level = 4, .hits = 9, .energy = 2.5f});
			require(manager.hasGlobalState<TestProgressGlobal>(), "Registered global state must be present.");
			require(manager.getGlobalState<const TestProgressGlobal>()->level == 4,
					"cvref-normalized getGlobalState must resolve to the same state.");

			// Designated-initializer + SnapshotMode::Skip
			manager.registerGlobalState<TestLaunchConfig>({.mobileMode = true, .width = 640, .height = 480},
														  SnapshotMode::Skip);
			require(manager.getGlobalState<TestLaunchConfig>()->mobileMode, "Launch config must retain mobileMode.");

			// Lvalue & rvalue deduced and explicit forms
			TestLaunchConfig lval{.mobileMode = false, .width = 1024, .height = 768};
			manager.registerGlobalState(lval, SnapshotMode::Skip);
			require(manager.getGlobalState<TestLaunchConfig>()->width == 1024,
					"Deduced lvalue registration must copy state.");
			manager.registerGlobalState<TestLaunchConfig>(lval, SnapshotMode::Skip);
			require(manager.getGlobalState<TestLaunchConfig>()->height == 768,
					"Explicit lvalue registration must copy state.");
			TestLaunchConfig rval{.mobileMode = true, .width = 1280, .height = 720};
			manager.registerGlobalState(std::move(rval), SnapshotMode::Skip);
			require(manager.getGlobalState<TestLaunchConfig>()->width == 1280,
					"Deduced rvalue registration must move state.");

			// Multi-arg in-place and non-copyable/non-movable in-place construction
			auto& multi = manager.registerGlobalState<TestMultiArgGlobal>(11, 22);
			require(multi.a == 11 && multi.b == 22, "Multi-arg in-place global state must construct properly.");
			auto& nonCopy = manager.registerGlobalState<NonCopyableGlobal>(SnapshotMode::Skip, 99);
			require(nonCopy.value == 99, "Non-copyable global state must construct in place.");

			// LIFO teardown tracking
			manager.registerGlobalState<LifoFirst>(SnapshotMode::Skip).log = &destructionLog;
			manager.registerGlobalState<LifoSecond>(SnapshotMode::Skip).log = &destructionLog;

			// Load a scene and verify transparent forwarding from SceneManager::getGlobalState
			manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("gs-reg-scene");
			manager.loadScene("gs-reg-scene");
			require(manager.areGlobalStatesLocked(), "Loading a scene must lock global state registration.");

			auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());
			require(scene.registry->hasGlobalState<TestProgressGlobal>(),
					"Active scene registry must receive registered global states.");
			scene.registry->getGlobalState<TestProgressGlobal>()->hits = 42;
			require(manager.getGlobalState<TestProgressGlobal>()->hits == 42,
					"SceneManager::getGlobalState must forward to active scene registry.");
			require(scene.registry->getGlobalState<NonCopyableGlobal>()->value == 99,
					"Non-copyable global state must survive move into scene registry.");
		}

		require(destructionLog.size() == 2 && destructionLog[0] == 2 && destructionLog[1] == 1,
				"Global states must be destroyed in reverse creation order (LIFO).");
	}

	class GlobalLifecycleSceneA : public WeirdTests::InspectableScene<Scene2D>
	{
	protected:
		void onStart(Registry& reg, ServiceProvider& svc) override
		{
			InspectableScene::onStart(reg, svc);
			auto* progress = reg.getGlobalState<TestProgressGlobal>();
			auto* launch = reg.getGlobalState<const TestLaunchConfig>();
			require(progress != nullptr && launch != nullptr, "SceneA must see registered global states.");
			require(progress->level == 1 && progress->hits == 0 && launch->mobileMode,
					"SceneA must see values initialized before start.");
			progress->level = 3;
			progress->hits = 7;
		}

		void onDestroy(Registry& reg, ServiceProvider&) override
		{
			auto* progress = reg.getGlobalState<TestProgressGlobal>();
			require(progress != nullptr, "Global state must remain accessible in onDestroy.");
			progress->hits += 1;
		}
	};

	class GlobalLifecycleSceneB : public WeirdTests::InspectableScene<Scene2D>
	{
	protected:
		void onStart(Registry& reg, ServiceProvider& svc) override
		{
			InspectableScene::onStart(reg, svc);
			auto* progress = reg.getGlobalState<TestProgressGlobal>();
			auto* launch = reg.getGlobalState<const TestLaunchConfig>();
			require(progress != nullptr && launch != nullptr, "SceneB must see global states from SceneA.");
			require(progress->level == 3 && progress->hits == 8 && launch->mobileMode,
					"SceneB must receive mutations from SceneA onStart and onDestroy.");
			progress->level = 5;
		}

		void onDestroy(Registry& reg, ServiceProvider&) override
		{
			auto* progress = reg.getGlobalState<TestProgressGlobal>();
			require(progress != nullptr, "Global state must remain accessible in SceneB onDestroy.");
			progress->hits = 99;
		}
	};

	void testGlobalStateCrossSceneLifecycle()
	{
		ScopedGlobalStateReset resetGuard;
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);

		manager.registerGlobalState<TestProgressGlobal>({.level = 1, .hits = 0, .energy = 5.0f});
		manager.registerGlobalState<TestLaunchConfig>({.mobileMode = true}, SnapshotMode::Skip);

		manager.registerScene<GlobalLifecycleSceneA>("gs-lifecycle-a");
		manager.registerScene<GlobalLifecycleSceneB>("gs-lifecycle-b");

		manager.loadScene("gs-lifecycle-a");
		require(manager.getGlobalState<TestProgressGlobal>()->level == 3,
				"SceneA mutations must be visible via SceneManager.");

		// Invalid scene name must not unload or lose global state
		manager.loadScene("gs-nonexistent-scene");
		require(manager.getCurrentScene() != nullptr && manager.getGlobalState<TestProgressGlobal>()->level == 3,
				"Failed loadScene must preserve active scene and global state.");

		// Transition to SceneB
		manager.loadScene("gs-lifecycle-b");
		require(manager.getGlobalState<TestProgressGlobal>()->level == 5,
				"SceneB mutations must be visible via SceneManager.");

		// Clean unload (mirrors app quit path)
		manager.unloadCurrentScene();
		require(manager.getCurrentScene() == nullptr, "unloadCurrentScene must clear active scene.");
		require(manager.getGlobalState<TestProgressGlobal>()->level == 5 &&
					manager.getGlobalState<TestProgressGlobal>()->hits == 99,
				"Global state mutations from SceneB onDestroy must be reclaimed by SceneManager on unload.");
		require(manager.getGlobalState<TestLaunchConfig>()->mobileMode,
				"Launch config must survive scene unload cleanly.");
	}

	struct ReloadLocalState
	{
		int value = 0;
		int sceneTag = 0;
		uint64_t instanceSeq = 0;
	};

	template <int SceneTag> class ReloadTrackingScene : public WeirdTests::InspectableScene<Scene2D>
	{
	public:
		inline static uint64_t s_nextInstanceSeq = 0;

	protected:
		void onStart(Registry& reg, ServiceProvider& svc) override
		{
			InspectableScene::onStart(reg, svc);
			auto& local = reg.emplaceState<ReloadLocalState>();
			local.value = 1;
			local.sceneTag = SceneTag;
			local.instanceSeq = ++s_nextInstanceSeq;
			if (auto* progress = reg.getGlobalState<TestProgressGlobal>())
			{
				progress->level += 1;
			}
		}

		void onDestroy(Registry& reg, ServiceProvider&) override
		{
			if (auto* progress = reg.getGlobalState<TestProgressGlobal>())
			{
				progress->hits += 1;
			}
		}
	};

	void testSceneManagerLoadNextScene()
	{
		struct ScopedSceneManagerReset
		{
			ScopedSceneManagerReset()
			{
				auto& m = SceneManager::getInstance();
				m.clearScenes();
				m.resetGlobalStates();
			}
			~ScopedSceneManagerReset()
			{
				auto& m = SceneManager::getInstance();
				m.clearScenes();
				m.resetGlobalStates();
			}
		} resetGuard;

		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);

		// Calling loadNextScene with no scenes registered must not crash or load anything.
		manager.loadNextScene();
		require(manager.getCurrentScene() == nullptr, "loadNextScene with zero scenes must leave no active scene.");

		// Single registered scene: loadNextScene must reload it cleanly.
		ReloadTrackingScene<1>::s_nextInstanceSeq = 0;
		ReloadTrackingScene<2>::s_nextInstanceSeq = 0;
		manager.registerGlobalState<TestProgressGlobal>({.level = 1, .hits = 0, .energy = 5.0f});
		manager.registerScene<ReloadTrackingScene<1>>("solo");

		manager.loadScene(0);
		auto* first = static_cast<ReloadTrackingScene<1>*>(manager.getCurrentScene());
		require(first != nullptr && first->registry->getState<ReloadLocalState>()->sceneTag == 1,
				"Single scene must load at index 0.");
		const uint64_t firstInstanceSeq = first->registry->getState<ReloadLocalState>()->instanceSeq;
		require(manager.getGlobalState<TestProgressGlobal>()->level == 2 &&
					manager.getGlobalState<TestProgressGlobal>()->hits == 0,
				"Initial load must run onStart once without onDestroy.");

		first->services->time().setTime(2.5);
		first->registry->getState<ReloadLocalState>()->value = 42;
		first->services->sceneControl().goToNextScene();

		manager.loadNextScene();
		auto* second = static_cast<ReloadTrackingScene<1>*>(manager.getCurrentScene());
		require(second != nullptr && second->registry->getState<ReloadLocalState>()->sceneTag == 1,
				"Reloaded single scene must stay on scene 1.");
		const uint64_t secondInstanceSeq = second->registry->getState<ReloadLocalState>()->instanceSeq;
		require(secondInstanceSeq == firstInstanceSeq + 1,
				"Single-scene loadNextScene must instantiate a fresh Scene.");
		require(second->services->time().time() == 0.0,
				"Reloaded scene must reset simulation time for transition ramp.");
		require(second->registry->getState<ReloadLocalState>()->value == 1,
				"Reloaded scene must reset scene-local state.");
		require(manager.getGlobalState<TestProgressGlobal>()->level == 3 &&
					manager.getGlobalState<TestProgressGlobal>()->hits == 1,
				"Single-scene loadNextScene must run old onDestroy, preserve global state, and run new onStart.");

		// Subsequent getCurrentScene must not trigger another reload.
		auto* stable = static_cast<ReloadTrackingScene<1>*>(manager.getCurrentScene());
		require(stable != nullptr && stable->registry->getState<ReloadLocalState>()->instanceSeq == secondInstanceSeq &&
					manager.getGlobalState<TestProgressGlobal>()->level == 3,
				"getCurrentScene must not reload again once pending transition is consumed.");

		// Re-registering an existing name must not duplicate entries; multi-scene cycling still works.
		manager.registerScene<ReloadTrackingScene<1>>("solo");
		manager.registerScene<ReloadTrackingScene<2>>("second");
		manager.loadNextScene();
		auto* cycledToSecond = static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());
		require(cycledToSecond != nullptr && cycledToSecond->registry->getState<ReloadLocalState>()->sceneTag == 2,
				"loadNextScene must advance from 'solo' to 'second'.");
		manager.loadNextScene();
		auto* wrappedToSolo = static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());
		require(wrappedToSolo != nullptr && wrappedToSolo->registry->getState<ReloadLocalState>()->sceneTag == 1,
				"loadNextScene must wrap from 'second' back to 'solo'.");

		// Unloading must cancel any queued scene transition.
		manager.loadNextScene();
		manager.unloadCurrentScene();
		require(manager.getCurrentScene() == nullptr,
				"unloadCurrentScene must clear active scene and cancel pending loadNextScene.");
	}

	void testGlobalStateSnapshots()
	{
		// 1. Full round-trip via SerializationService::saveSnapshot / loadSnapshot
		//    with SnapshotMode::Include and SnapshotMode::Skip
		{
			ScopedGlobalStateReset resetGuard;
			auto& manager = SceneManager::getInstance();
			PhysicsSettings settings;
			settings.runSimulationInThread = false;
			manager.setPhysicsSettings(settings);

			manager.registerGlobalState<TestProgressGlobal>({.level = 2, .hits = 6, .energy = 7.5f});
			manager.registerGlobalState<TestLaunchConfig>({.mobileMode = true, .width = 640, .height = 480},
														  SnapshotMode::Skip);
			manager.registerGlobalState<OwningState>(SnapshotMode::Skip, OwningState{"editor-path", {1, 2, 3}});
			manager.registerGlobalState<First::Global>({.number = 101});
			manager.registerGlobalState<Second::Global>({.number = 202});

			manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("gs-snap-scene");
			manager.loadScene("gs-snap-scene");
			auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;
			auto& svc = *scene.services;

			require(reg.canSerializeSnapshot(),
					"Non-POD global state with SnapshotMode::Skip must not block snapshots.");

			const Entity e = reg.createEntity();
			reg.addComponent<First::Value>(e).number = 33;
			reg.emplaceState<First::State>().number = 44;

			WeirdTests::SnapshotFile snap;
			svc.serialization().saveSnapshot(snap.path.string());
			require(std::filesystem::exists(snap.path), "Snapshot with global states must save to disk.");

			// Mutate everything
			reg.getComponent<First::Value>(e).number = 999;
			reg.getState<First::State>()->number = 888;
			reg.getGlobalState<TestProgressGlobal>()->level = 99;
			reg.getGlobalState<TestProgressGlobal>()->hits = 777;
			reg.getGlobalState<TestProgressGlobal>()->energy = 0.0f;
			reg.getGlobalState<First::Global>()->number = 1;
			reg.getGlobalState<Second::Global>()->number = 2;
			reg.getGlobalState<TestLaunchConfig>()->mobileMode = false;
			reg.getGlobalState<OwningState>()->name = "mutated-path";

			require(svc.serialization().loadSnapshot(snap.path.string()),
					"Snapshot with global states must restore cleanly.");
			require(reg.getComponent<First::Value>(e).number == 33, "Component must roll back.");
			require(reg.getState<First::State>()->number == 44, "Scene state must roll back.");
			require(reg.getGlobalState<TestProgressGlobal>()->level == 2 &&
						reg.getGlobalState<TestProgressGlobal>()->hits == 6 &&
						reg.getGlobalState<TestProgressGlobal>()->energy == 7.5f,
					"Include global state must roll back.");
			require(reg.getGlobalState<First::Global>()->number == 101 &&
						reg.getGlobalState<Second::Global>()->number == 202,
					"Namespaced global states must remain distinct across snapshots.");
			require(!reg.getGlobalState<TestLaunchConfig>()->mobileMode,
					"SnapshotMode::Skip launch config must keep its live value across snapshot load.");
			require(reg.getGlobalState<OwningState>()->name == "mutated-path",
					"SnapshotMode::Skip non-POD global state must keep its live value.");
		}

		// 2. Non-POD global state with SnapshotMode::Include rejects snapshots
		{
			ScopedGlobalStateReset resetGuard;
			auto& manager = SceneManager::getInstance();
			PhysicsSettings settings;
			settings.runSimulationInThread = false;
			manager.setPhysicsSettings(settings);

			manager.registerGlobalState<OwningState>(OwningState{"bad", {1}});
			manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("gs-snap-unsupported");
			manager.loadScene("gs-snap-unsupported");
			auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());

			require(!scene.registry->canSerializeSnapshot(),
					"Non-POD global state with SnapshotMode::Include must reject snapshots.");
			std::stringstream rejected;
			require(!scene.registry->serializeSnapshot(rejected),
					"Unsupported global state must not write snapshot bytes.");
			require(rejected.str().empty(), "Rejected global state snapshot must write zero bytes.");
		}

		// 3. Skipping unregistered or SnapshotMode::Skip global state blocks from a snapshot stream
		std::string savedWithExtra;
		{
			ScopedGlobalStateReset resetGuard;
			auto& manager = SceneManager::getInstance();
			PhysicsSettings settings;
			settings.runSimulationInThread = false;
			manager.setPhysicsSettings(settings);

			manager.registerGlobalState<TestProgressGlobal>({.level = 7, .hits = 12, .energy = 3.0f});
			manager.registerGlobalState<ExtraSnapshotGlobal>({.secret = 555});
			manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("gs-snap-extra-src");
			manager.loadScene("gs-snap-extra-src");
			auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());

			std::stringstream ss;
			require(scene.registry->serializeSnapshot(ss), "Source snapshot with ExtraSnapshotGlobal must save.");
			savedWithExtra = ss.str();
		}

		{
			ScopedGlobalStateReset resetGuard;
			auto& manager = SceneManager::getInstance();
			PhysicsSettings settings;
			settings.runSimulationInThread = false;
			manager.setPhysicsSettings(settings);

			manager.registerGlobalState<TestProgressGlobal>({.level = 1, .hits = 0, .energy = 0.0f});
			// ExtraSnapshotGlobal registered as Skip (must not be overwritten even though stream contains it)
			manager.registerGlobalState<ExtraSnapshotGlobal>({.secret = 999}, SnapshotMode::Skip);
			manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("gs-snap-extra-skip");
			manager.loadScene("gs-snap-extra-skip");
			auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());

			std::stringstream in(savedWithExtra);
			require(scene.registry->deserializeSnapshot(in),
					"Snapshot containing a block marked Skip locally must still load.");
			require(scene.registry->getGlobalState<TestProgressGlobal>()->level == 7,
					"Included global state must restore alongside skipped block.");
			require(scene.registry->getGlobalState<ExtraSnapshotGlobal>()->secret == 999,
					"Locally skipped global state must not be overwritten by snapshot.");
		}

		{
			ScopedGlobalStateReset resetGuard;
			auto& manager = SceneManager::getInstance();
			PhysicsSettings settings;
			settings.runSimulationInThread = false;
			manager.setPhysicsSettings(settings);

			manager.registerGlobalState<TestProgressGlobal>({.level = 1, .hits = 0, .energy = 0.0f});
			// ExtraSnapshotGlobal completely unregistered
			manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("gs-snap-extra-unreg");
			manager.loadScene("gs-snap-extra-unreg");
			auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());

			std::stringstream in(savedWithExtra);
			require(scene.registry->deserializeSnapshot(in),
					"Snapshot containing an unregistered global state must skip it and succeed.");
			require(scene.registry->getGlobalState<TestProgressGlobal>()->level == 7,
					"Registered global state must restore when an unregistered block is skipped.");
		}

		// 4. Transactional rollback on corrupted/truncated/duplicate/mismatched global state section
		{
			ScopedGlobalStateReset resetGuard;
			auto& manager = SceneManager::getInstance();
			PhysicsSettings settings;
			settings.runSimulationInThread = false;
			manager.setPhysicsSettings(settings);

			manager.registerGlobalState<TestProgressGlobal>({.level = 10, .hits = 20, .energy = 4.0f});
			manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("gs-snap-corrupt");
			manager.loadScene("gs-snap-corrupt");
			auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());
			auto& reg = *scene.registry;

			const Entity live = reg.createEntity();
			reg.addComponent<First::Value>(live).number = 77;
			reg.emplaceState<First::State>().number = 88;

			// 4a. Truncated right inside the global state section
			std::stringstream truncated(savedWithExtra.substr(0, savedWithExtra.size() - 3));
			require(!reg.deserializeSnapshot(truncated), "Truncated global state section must reject load.");
			require(reg.getComponent<First::Value>(live).number == 77 && reg.getState<First::State>()->number == 88 &&
						reg.getGlobalState<TestProgressGlobal>()->level == 10,
					"Failed global state load must leave components, scene state, and global state untouched.");

			// 4b. Size mismatch in global state block
			{
				std::stringstream bad;
				uint32_t magic = Registry::SNAPSHOT_MAGIC;
				uint32_t version = Registry::SNAPSHOT_VERSION;
				double simTime = 0.0;
				uint32_t zero = 0;
				uint32_t globalCount = 1;
				std::string gName = WeirdEngine::internal::demangleTypeName<TestProgressGlobal>();
				uint32_t nameLen = static_cast<uint32_t>(gName.size());
				uint32_t wrongElemSize = static_cast<uint32_t>(sizeof(TestProgressGlobal) + 8);
				std::vector<char> dummy(wrongElemSize, 0);

				bad.write(reinterpret_cast<char*>(&magic), 4);
				bad.write(reinterpret_cast<char*>(&version), 4);
				bad.write(reinterpret_cast<char*>(&simTime), 8);
				bad.write(reinterpret_cast<char*>(&zero), 4); // entityCount
				bad.write(reinterpret_cast<char*>(&zero), 4); // freeCount
				bad.write(reinterpret_cast<char*>(&zero), 4); // managerCount
				bad.write(reinterpret_cast<char*>(&zero), 4); // sceneStateCount
				bad.write(reinterpret_cast<char*>(&globalCount), 4);
				bad.write(reinterpret_cast<char*>(&nameLen), 4);
				bad.write(gName.data(), nameLen);
				bad.write(reinterpret_cast<char*>(&wrongElemSize), 4);
				bad.write(dummy.data(), dummy.size());

				require(!reg.deserializeSnapshot(bad), "Global state size mismatch must reject load.");
				require(reg.getComponent<First::Value>(live).number == 77 &&
							reg.getState<First::State>()->number == 88 &&
							reg.getGlobalState<TestProgressGlobal>()->level == 10,
						"Size mismatch in global state must preserve live registry.");
			}

			// 4c. Duplicate global state block
			{
				std::stringstream bad;
				uint32_t magic = Registry::SNAPSHOT_MAGIC;
				uint32_t version = Registry::SNAPSHOT_VERSION;
				double simTime = 0.0;
				uint32_t zero = 0;
				uint32_t globalCount = 2;
				std::string gName = WeirdEngine::internal::demangleTypeName<TestProgressGlobal>();
				uint32_t nameLen = static_cast<uint32_t>(gName.size());
				uint32_t elemSize = static_cast<uint32_t>(sizeof(TestProgressGlobal));
				TestProgressGlobal payload{.level = 1, .hits = 2, .energy = 3.0f};

				bad.write(reinterpret_cast<char*>(&magic), 4);
				bad.write(reinterpret_cast<char*>(&version), 4);
				bad.write(reinterpret_cast<char*>(&simTime), 8);
				bad.write(reinterpret_cast<char*>(&zero), 4); // entityCount
				bad.write(reinterpret_cast<char*>(&zero), 4); // freeCount
				bad.write(reinterpret_cast<char*>(&zero), 4); // managerCount
				bad.write(reinterpret_cast<char*>(&zero), 4); // sceneStateCount
				bad.write(reinterpret_cast<char*>(&globalCount), 4);
				for (int rep = 0; rep < 2; ++rep)
				{
					bad.write(reinterpret_cast<char*>(&nameLen), 4);
					bad.write(gName.data(), nameLen);
					bad.write(reinterpret_cast<char*>(&elemSize), 4);
					bad.write(reinterpret_cast<char*>(&payload), sizeof(payload));
				}

				require(!reg.deserializeSnapshot(bad), "Duplicate global state block must reject load.");
				require(reg.getComponent<First::Value>(live).number == 77 &&
							reg.getState<First::State>()->number == 88 &&
							reg.getGlobalState<TestProgressGlobal>()->level == 10,
						"Duplicate global state block must preserve live registry.");
			}
		}
	}

	void testSceneMetadataAndUpdateSDF()
	{
		ScopedGlobalStateReset resetGuard;
		auto& manager = SceneManager::getInstance();
		PhysicsSettings settings;
		settings.runSimulationInThread = false;
		manager.setPhysicsSettings(settings);

		manager.registerScene<WeirdTests::InspectableScene<Scene2D>>("meta-sdf-snap");
		manager.loadScene("meta-sdf-snap");
		auto& scene = *static_cast<WeirdTests::InspectableScene<Scene2D>*>(manager.getCurrentScene());
		auto& reg = *scene.registry;
		auto& svc = *scene.services;

		using namespace WeirdEngine::SDF;
		const ShapeId floorId = svc.shapes().registerSDF(sdCircle(point(), 2.0f));
		const size_t sdfCountAfterRegister = svc.shapes().getSDFs().size();

		float vars[8] = {0.0f};
		const Entity floor = svc.shapes().addShape({.shapeId = floorId,
													.variables = vars,
													.material = 1,
													.combination = CombinationType::Addition,
													.hasCollision = true,
													.layer = 0});
		const Entity hud = reg.createEntity();
		svc.names().setName(floor, "floor");
		svc.tags().addTag(floor, "terrain");
		svc.serialization().blacklistEntity(hud);

		WeirdTests::SnapshotFile snap;
		require(svc.serialization().saveSnapshot(snap.path.string()), "Metadata snapshot must save.");

		// Simulate moving to another level: change names, tags, blacklist, and overwrite floor SDF.
		svc.names().removeName(floor);
		svc.names().setName(hud, "floor");
		svc.tags().removeAllTags(floor);
		svc.tags().addTag(hud, "other");
		svc.serialization().unblacklistEntity(hud);
		svc.serialization().blacklistEntity(floor);

		require(!svc.shapes().updateSDF(DefaultShapes::Circle, sdCircle(point(), 1.0f)),
				"updateSDF must reject built-in ShapeIds.");
		require(svc.shapes().updateSDF(floorId, sdCircle(point(), 10.0f)),
				"updateSDF must replace custom SDF in-place.");
		require(svc.shapes().getSDFs().size() == sdfCountAfterRegister, "updateSDF must not append a new SDF slot.");
		require(svc.physics().sampleDistance(vec2(5.0f, 0.0f)) < 0.0f,
				"Updated floor SDF (radius 10) must enclose (5, 0).");

		require(svc.serialization().loadSnapshot(snap.path.string()), "Metadata snapshot must load.");
		require(svc.names().getEntityByName("floor") == floor && !svc.names().hasName(hud),
				"loadSnapshot must restore entity names.");
		require(svc.tags().hasTag(floor, "terrain") && !svc.tags().hasTag(hud, "other"),
				"loadSnapshot must restore entity tags.");
		require(svc.serialization().isBlacklisted(hud) && !svc.serialization().isBlacklisted(floor),
				"loadSnapshot must restore serialization blacklist.");

		// Rebuild procedural SDF as a snapshot-loaded system would.
		require(svc.shapes().updateSDF(floorId, sdCircle(point(), 2.0f)),
				"updateSDF must restore original procedural SDF in-place.");
		require(svc.physics().sampleDistance(vec2(5.0f, 0.0f)) > 2.5f,
				"Restored floor SDF (radius 2) must place (5, 0) outside at distance ~3.");

		// Verify parameterized sdTerrain matches constant sdTerrain and restores via Shape::parameters.
		{
			std::vector<glm::vec2> constPtsA = {{0.0f, 5.0f}, {10.0f, 5.0f}, {20.0f, 12.0f}, {30.0f, 8.0f}};
			std::vector<Vec2Expr> paramPts;
			for (size_t i = 0; i < constPtsA.size(); ++i)
			{
				paramPts.push_back({Expr(constPtsA[i].x), Expr(var(static_cast<int>(i)))});
			}

			Expr constTerrain = sdTerrain(point(), constPtsA, 3.0f);
			Expr paramTerrain = sdTerrain(point(), paramPts, Expr(3.0f));
			const ShapeId paramTerrainId = svc.shapes().registerSDF(paramTerrain);

			float varsA[8] = {5.0f, 5.0f, 12.0f, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f};
			const Entity terrainEnt = svc.shapes().addShape({.shapeId = paramTerrainId,
															 .variables = varsA,
															 .material = 1,
															 .combination = CombinationType::Addition,
															 .hasCollision = true,
															 .layer = 1});

			// Compare CPU SDF evaluation at several probe points against constant sdTerrain
			float evalParams[12] = {0.0f};
			const auto& terrainShape = reg.getComponent<Shape>(terrainEnt);
			for (const vec2 probe : {vec2(5.0f, 6.0f), vec2(15.0f, 10.0f), vec2(25.0f, 4.0f), vec2(18.0f, 15.0f)})
			{
				packSdfParameters(evalParams, terrainShape.parameters, 0.0f, probe, 0.0f);
				const float dConst = constTerrain.node->getValue(evalParams);
				const float dParam = svc.shapes().evaluateShape2D(terrainShape, probe);
				require(std::abs(dConst - dParam) < 1e-4f,
						"Parameterized sdTerrain must match constant sdTerrain distance.");
			}

			// Verify dynamic Bounds2DExpr produces the same tight AABB as constant sdTerrain
			vec2 constMin, constMax, paramMin, paramMax;
			constTerrain.bounds->evaluate(evalParams, constMin, constMax);
			paramTerrain.bounds->evaluate(evalParams, paramMin, paramMax);
			require(glm::length(constMin - paramMin) < 1e-4f && glm::length(constMax - paramMax) < 1e-4f,
					"Parameterized sdTerrain bounds must match constant sdTerrain bounds.");

			// Snapshot terrain A, mutate heights to terrain B (much higher), then restore snapshot
			WeirdTests::SnapshotFile terrainSnap;
			require(svc.serialization().saveSnapshot(terrainSnap.path.string()), "Terrain snapshot must save.");

			auto& mutableTerrain = reg.getComponent<Shape>(terrainEnt);
			mutableTerrain.parameters[0] = 25.0f;
			mutableTerrain.parameters[1] = 25.0f;
			mutableTerrain.parameters[2] = 25.0f;
			mutableTerrain.parameters[3] = 25.0f;
			reg.setComponentDirty(mutableTerrain);
			require(svc.physics().sampleDistance(vec2(5.0f, 20.0f), false, 1) < 0.0f,
					"Mutated terrain (height 25) must enclose (5, 20).");

			require(svc.serialization().loadSnapshot(terrainSnap.path.string()), "Terrain snapshot must load.");
			require(svc.physics().sampleDistance(vec2(5.0f, 20.0f), false, 1) > 10.0f,
					"Restored terrain snapshot (height 5) must place (5, 20) outside.");
		}
	}
} // namespace

int main(int argc, char** argv)
{
	return WeirdTests::runTests(argc, argv, "WeirdSnapshotTests",
								{
									{"UnsupportedTypes", testUnsupportedTypes},
									{"TypeIdentity", testTypeIdentity},
									{"DeferredDestruction", testDeferredDestruction},
									{"DamagedSnapshots", testDamagedSnapshots},
									{"DeterministicSnapshots", testDeterministicSnapshots},
									{"GlobalStateRegistrationAndAccess", testGlobalStateRegistrationAndAccess},
									{"GlobalStateCrossSceneLifecycle", testGlobalStateCrossSceneLifecycle},
									{"SceneManagerLoadNextScene", testSceneManagerLoadNextScene},
									{"GlobalStateSnapshots", testGlobalStateSnapshots},
									{"SceneMetadataAndUpdateSDF", testSceneMetadataAndUpdateSDF},
								});
}
