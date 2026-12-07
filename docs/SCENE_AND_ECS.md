# Scene and ECS Architecture Guide

This document explains how to build scenes, manage entities and components, and write system logic in Weird Engine.
All instructions follow the ASD-STE100 Simplified Technical English standard.

---

## 1. Project Setup and Building

Weird Engine includes a pre-configured template project in `examples/empty-project`.
Use this template to create new games.

### Build Configuration

Open `CMakeLists.txt` in your game directory to configure engine linking options.

#### Option A: Using a Local Engine Copy

Set `USE_LOCAL_WEIRD_ENGINE` to `ON` (default).
Set `WEIRD_ENGINE_LOCAL_PATH` to your engine directory relative to `CMakeLists.txt`:

```cmake
set(USE_LOCAL_WEIRD_ENGINE ON)
set(WEIRD_ENGINE_LOCAL_PATH "../weird-engine/")
```

#### Option B: Automatic GitHub Download

Set `USE_LOCAL_WEIRD_ENGINE` to `OFF`.
CMake uses `FetchContent` to download Weird Engine from GitHub:

```cmake
set(USE_LOCAL_WEIRD_ENGINE OFF)
```

### Compiling Your Project

Run these CMake commands from your project root:

```bash
cmake -B build -S .
cmake --build build
```

---

## 2. Building a Scene

Scenes inherit from one of three base classes defined in `include/weird-engine/Scene.h`:

- `Scene2D`: Standard 2D Signed Distance Field (SDF) ray marching and PBD physics.
- `Scene3D`: 3D SDF ray marching path.
- `SceneBoth`: Combined 2D and 3D ray marching paths.

### Registering Scenes

Register your scene class in `main()` with the singleton `SceneManager`:

```cpp
#include <weird-engine.h>

using namespace WeirdEngine;

class MainGameScene : public Scene2D
{
public:
	MainGameScene()
	{
		addStartSystem(onStartSystem);
		addUpdateSystem(onUpdateSystem);
	}
};

int main(int argc, char* argv[])
{
	SceneManager& sceneManager = SceneManager::getInstance();
	sceneManager.registerScene<MainGameScene>("main-game");

	DisplaySettings displaySettings{};
	PhysicsSettings physicsSettings{};
	AudioSettings audioSettings{};

	start(sceneManager, displaySettings, physicsSettings, audioSettings, argc, argv);
}
```

---

## 3. Entity Component System (ECS)

The `Registry` class manages entity IDs and component storage.

### Strong-Typed IDs: `Entity` and `SimulationID`

`Entity` and `SimulationID` are distinct, strongly-typed 4-byte structs (`sizeof == 4`) rather than plain integer aliases.
- **Type Safety**: Accidental cross-assignments (`entity = simId;`) or cross-comparisons (`if (entity == simId)`) fail at compile-time.
- **Zero Overhead**: Trivially copyable, passed in CPU registers, and standard layout.
- **Array Indexing**: Both provide implicit `operator size_t()` conversion, allowing direct indexing into arrays and vectors (`myVector[entity]`).
- **Sentinel Values**: Uninitialized or invalid IDs are represented by `INVALID_ENTITY` and `INVALID_SIMULATION_ID`.

### Creating and Destroying Entities

Call `registry.createEntity()` to generate an entity ID:

```cpp
Entity entity = registry.createEntity();
if (entity == INVALID_ENTITY)
{
	// Capacity exceeded
	return;
}
```

Call `registry.destroyEntity(entity)` to remove an entity and all attached components:

```cpp
registry.destroyEntity(entity);
```

### Entity Capacity & Graceful Limit Handling

The ECS supports up to `MAX_ENTITIES` (10,000) active entities:
- If capacity is exceeded, `registry.createEntity()` gracefully returns `INVALID_ENTITY` and logs a throttled error via `Logger::error` instead of aborting or crashing.
- Operations on `INVALID_ENTITY` (such as `addComponent` or `getComponent`) log descriptive errors and safely return fallback references without throwing uncaught exceptions.
- You can query capacity before allocating:
  ```cpp
  if (registry.canCreateEntity())
  {
  	Entity e = registry.createEntity();
  }

  size_t remaining = registry.getAvailableEntityCount();
  bool valid = registry.isEntityValid(entity);
  ```

### Adding and Accessing Components

Add components to an entity using `registry.addComponent<T>(entity)`:

```cpp
auto& transform = registry.addComponent<Transform>(entity);
transform.position = vec3(10.0f, 5.0f, 0.0f);

auto& dot = registry.addComponent<Dot>(entity);
dot.materialId = services.materials2D().getHandle("my_mat").id;

auto& rb = registry.addComponent<RigidBody2D>(entity);
rb.mass = 1.0f;
rb.velocity = vec2(0.0f, 5.0f);
```

Retrieve components using `registry.getComponent<T>(entity)`:

```cpp
auto& transform = registry.getComponent<Transform>(entity);
```

Component type parameters are normalized with `std::remove_cvref_t`, so
cv-qualified or reference spellings resolve to the stored component type:
`registry.getComponent<const Transform>(entity)` is the same component as
`registry.getComponent<Transform>(entity)`.

Check component existence using `registry.hasComponent<T>(entity)`:

```cpp
if (registry.hasComponent<RigidBody2D>(entity))
{
	// Perform action
}
```

Mark modified components dirty when required by rendering or physics systems:

```cpp
registry.setComponentDirty(rb);
```

### Creating Custom Component Types (Pure Aggregates)

Define custom components as plain C++ structures (**pure aggregates**) with in-class default member initializers:

```cpp
struct Health
{
	int current = 100;
	int max = 100;
};
```

> [!IMPORTANT]
> Do **not** declare default or parameterized constructors (e.g. `Health() = default;` or `Health(int m) : max(m) {}`). In C++20, any user-declared constructor suppresses aggregate initialization (`Health{.current = 50}`). With in-class initializers, constructors are unnecessary and pure aggregates ensure optimal compatibility with `ComponentArray<T>` storage.

The `Registry` registers component types automatically during first access.
You can also register component types explicitly:

```cpp
registry.registerComponent<Health>();
```

### Scene State (Registry-Owned)

Systems do not keep local state variables inside the scene class. Store
scene-wide data in a **scene state**: one instance per type, owned by the
registry and shared by every system. Register the system that creates it as
the first `addStartSystem` entry, so it runs before the systems that read it:

```cpp
struct SceneState
{
	int score = 0;
	float spawnTimer = 0.0f;
	Entity playerEntity = INVALID_ENTITY;
};

void stateInitSystem(Registry& registry, ServiceProvider& services)
{
	registry.emplaceState<SceneState>();
}

inline SceneState& getState(Registry& registry)
{
	SceneState* state = registry.getState<SceneState>();
	WEIRD_ASSERT(state != nullptr, "SceneState is missing: stateInitSystem must run first");
	return *state;
}
```

- `emplaceState<T>(args...)` creates (or replaces) the state and returns a
  reference that stays valid until the state is replaced or removed.
- `getState<T>()` returns `nullptr` when no state was created;
  `hasState<T>()` checks existence; `removeState<T>()` destroys it.
- Type parameters are normalized with `std::remove_cvref_t`, so
  `getState<const SceneState>()` resolves to the same state as
  `getState<SceneState>()`.
- Scene states are not entities and are never copied between registries.
  Binary snapshots include supported value types.
- Like the rest of the registry, they are main-thread only.

### Global State (Cross-Scene)

Store data that must survive scene transitions in **global state**: one
instance per type, registered on `SceneManager` in `main()` before the first
scene loads. `SceneManager` moves the registered global states into the active
scene's `Registry` before `onStart` runs, and moves them back after `onDestroy`
runs (both on scene transitions and on clean application exit):

```cpp
struct GameProgress
{
	int level = 1;
	int hits = 0;
};

struct LaunchConfig
{
	bool mobileMode = false;
};

int main(int argc, char* argv[])
{
	SceneManager& sceneManager = SceneManager::getInstance();

	// Register global state alongside scenes before calling start().
	sceneManager.registerGlobalState<GameProgress>({.level = 1, .hits = 0});
	sceneManager.registerGlobalState<LaunchConfig>({.mobileMode = true}, SnapshotMode::Skip);

	sceneManager.registerScene<MainGameScene>("main-game");
	start(sceneManager, {}, {}, {}, argc, argv);
}
```

Inside any scene system, read and update global state through `Registry`:

```cpp
void hudSystem(Registry& registry, ServiceProvider& services)
{
	auto* progress = registry.getGlobalState<GameProgress>();
	const auto* config = registry.getGlobalState<const LaunchConfig>();
}
```

- Registration locks when the first scene loads. Scenes can read and modify
  registered global states (`getGlobalState<T>()`, `hasGlobalState<T>()`) but
  cannot add or remove global state types at runtime.
- `SceneManager::getGlobalState<T>()` forwards to the active scene's `Registry`
  while a scene is loaded and reads `SceneManager` directly before `start()` or
  after `unloadCurrentScene()` / exit.
- Binary snapshots include registered global states by default
  (`SnapshotMode::Include`, which requires `is_snapshot_serializable_v<T>`).
  Pass `SnapshotMode::Skip` for CLI/launch flags or non-POD tooling state that
  must not block or be overwritten by binary snapshots.
- Like the rest of the registry, global states are main-thread only.

### Binary Snapshots

Use `services.serialization().saveSnapshot(path)` and `loadSnapshot(path)` for a binary snapshot.
Saving finishes deferred deletions before it writes the registry.
Repeated destruction requests do not release an entity ID more than once.
The format uses full type names to separate types from different namespaces.

Raw snapshots accept trivially copyable value types by default.
GLM vectors and matrices are trivially copyable, so components made of them need no extra declaration.
Types that own memory, contain mutexes, or have virtual functions are unsupported.
Audited value types with custom copies or destructors can declare `static constexpr bool snapshotRawCompatible = true`.
This declaration promises that copying their bytes does not change resource ownership or object lifetimes.
All fields must contain values without ownership or process-specific addresses.
Specialize `WeirdEngine::is_snapshot_serializable_v<T>` to `false` for types that contain unmanaged runtime pointers.

A scene with unsupported state or populated components cannot save or load snapshots.
ImageScene disables the snapshot hotkeys because its state owns image buffers and a mutex.

Snapshots restore pause, gravity, damping, friction, and simulation input flags.
Override `onSnapshotLoaded(Registry&, ServiceProvider&)` to rebuild runtime data from restored components.
Physics remains paused during this callback.
RopeScene uses this callback to rebuild `BallData` from `RopeBall` components.
TetrominoScene uses it to restore the flag read by its physics callback.

The snapshot format is version 1.

---

## 4. System Dispatcher Architecture

Add scene logic by registering systems to stage dispatchers.

### System Function Signature

Systems are free functions or lambdas matching the `CoreSystem` signature:

```cpp
void systemName(Registry& registry, ServiceProvider& services);
```

### Registering Stage Systems

Register systems inside your Scene constructor:

- `addStartSystem`: Runs once after the scene is fully initialized (component managers, camera and scene file are ready).
- `addUpdateSystem`: Runs every frame for game logic.
- `addImGuiRenderSystem`: Runs during ImGui interface rendering.
- `addEntityCollisionSystem`: Dispatches main-thread entity collision events.
- `addEntityShapeCollisionSystem`: Dispatches main-thread entity shape collision events.
- `addDestroySystem`: Runs when replacing or exiting the scene.

```cpp
class ShowcaseScene : public Scene2D
{
public:
	ShowcaseScene()
	{
		addStartSystem(onStartSystem);
		addUpdateSystem(spawnSystem);
		addUpdateSystem(inputSystem);
		addUpdateSystem(uiSystem);
		addDestroySystem(onDestroySystem);
	}
};
```

Multiple systems registered to the same stage execute sequentially in registration order.

---

## 5. ServiceProvider Subsystems

The `ServiceProvider` parameter provides controlled access to engine subsystems.
Each service is a self-contained class in its own header under `include/weird-engine/services/`
(for example `TimeService.h`, `PhysicsService.h`). Their state is private; games interact only
through the public methods listed below. Code that needs a single service can include its header
directly instead of `ServiceProvider.h`.

| Subsystem | Service Call | Purpose |
|---|---|---|
| Input | `services.input()` | Query keys, mouse coordinates, and gamepads |
| Physics | `services.physics()` | Control gravity, damping, pause state, and query shapes/rigidbodies |
| Render | `services.render()` | Access camera, lights, and trigger shader updates |
| Shapes | `services.shapes()` | Register custom SDFs and spawn shapes (see [SDF Shapes Guide](SDF_SHAPES.md)) |
| Materials 2D | `services.materials2D()` | Create, share, and query 2D material definitions |
| Materials 3D | `services.materials3D()` | Create, share, and query 3D material definitions |
| Audio | `services.audio()` | Queue audio requests and read friction audio levels |
| Names | `services.names()` | Assign and query unique string names on entities |
| Serialization | `services.serialization()` | Save and load `.weird` files and blacklist entities |
| Time | `services.time()` | Read simulation time and frame delta time |
| Resources | `services.resources()` | Resolve asset paths and file storage operations |
| Scene Control | `services.sceneControl()` | Request scene transitions |
| Debug | `services.debug()` | Toggle fly camera and input debugging options |
| Random | `services.random()` | Deterministic and procedural random number generation |

---

## 6. Legacy Callbacks and Physics Thread Interaction

### Legacy Virtual Callbacks

You can override virtual callbacks in `Scene`:

- `onStart(Registry& registry, ServiceProvider& services)`
- `onUpdate(Registry& registry, ServiceProvider& services)`
- `onRender(Registry& registry, ServiceProvider& services, WeirdRenderer::RenderTarget& target)`

Use `onRender` when issuing direct 3D draw commands to the render target.

### Physics Thread Callbacks

Physics simulation steps run on a dedicated physics thread.
Override these virtual methods for mid-step physics logic:

```cpp
void onPhysicsStep(Simulation2D& simulation) override;
void onPhysicsRigidBodyCollision(Simulation2D& simulation, PhysicsCollisionEvent& event) override;
void onPhysicsShapeCollision(Simulation2D& simulation, PhysicsShapeCollisionEvent& event) override;
```

Physics thread callbacks receive `Simulation2D&` only.
Physics thread callbacks must NOT access `Registry` or `ServiceProvider` because the main thread owns the ECS.

### Physics Body User Data

Attach custom C++ structs to physics bodies by deriving from `BodyUserData`:

```cpp
struct CharacterData : BodyUserData
{
	static constexpr int TYPE = 1;

	CharacterData()
	{
		type = TYPE;
	}

	float jumpStrength = 10.0f;
	float restitution = 1.5f;
};
```

Pass ownership of the user data to the physics simulation:

```cpp
auto data = std::make_unique<CharacterData>();
data->jumpStrength = 12.0f;
services.physics().setUserData(rb.simulationId, std::move(data));
```

Query user data in physics thread callbacks safely using `getUserDataAs<T>`:

```cpp
void onPhysicsShapeCollision(Simulation2D& simulation, PhysicsShapeCollisionEvent& event) override
{
	if (auto* data = simulation.getUserDataAs<CharacterData>(event.body))
	{
		event.absortion *= 1.0f / data->restitution;
		event.friction *= 0.5f;
	}
}
```

### Scene Queries (Shapes and Rigidbodies)

`services.physics()` provides two main-thread scene queries. Both share the
`RaymarchResult { distance; entity; }` result type and take `includeRigidbodies`
to control whether rigidbodies are considered (`true` by default):

```cpp
// Point query: what is at this world coordinate? Returns the entity owning the
// closest surface and the signed distance to it (negative = inside a shape/body).
RaymarchResult sample = services.physics().sampleAt(worldPos);
if (sample.entity != INVALID_ENTITY && sample.distance < 0.0f)
{
	// The point is inside the returned entity's shape or rigidbody
}

// Ray query: march from origin along direction up to maxDistance. Returns the
// distance traveled to the first hit plus the owning entity, or
// {maxDistance, INVALID_ENTITY} when nothing is hit.
RaymarchResult hit = services.physics().raymarch(origin, direction, 0.001f, 150.0f);
if (hit.entity != INVALID_ENTITY)
{
	vec2 hitPoint = origin + direction * hit.distance;
}
```

Both queries respect shape combination/layer semantics and skip shapes with
`hasCollisions = false`. Rigidbodies are evaluated through the physics spatial
grid snapshot, so the queries stay safe on the main thread.

### Hit-Testing Rigidbodies and SimulationID Mapping

Rigidbodies are identified within the physics simulation by strongly-typed `SimulationID` (stored in `rb.simulationId`).
You can query rigidbodies at world positions and map between simulation and ECS entities:

```cpp
// Bodies-only pick: returns the rigidbody containing the position, or INVALID_ENTITY
Entity hitEntity = services.physics().getRigidbodyAt(mouseWorldPos);

// Translate a SimulationID back to its owning ECS Entity
Entity ownerEntity = services.physics().entityForSimulationId(rb.simulationId);
```

---

## 7. Sample Scene Reference

Working examples live in `examples/sample-scenes/`:

| Scene | Demonstrates |
|---|---|
| `RayQueryScene.h` | `PhysicsService::sampleAt` and `PhysicsService::raymarch` (see Section 6) |
| `RopeScene.h` | Rigidbody picking (`getRigidbodyAt`), springs, and distance constraints |
| `CollisionScene.h` | Collision callbacks, materials, and cursor-driven interaction |
| `ShapesCombinations.h` | Custom SDF registration and shape combination types |
