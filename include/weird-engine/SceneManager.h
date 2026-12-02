#pragma once
#include "Assert.h"
#include "ecs/StateTable.h"
#include "Logger.h"
#include "Scene.h"
#include <concepts>
#include <json/json.h>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "../weird-physics/PhysicsSettings.h"
namespace WeirdEngine
{
	using json = nlohmann::json;

	namespace internal
	{
		template <typename Target, typename... Args> struct FirstArgMatches : std::false_type
		{
		};

		template <typename Target, typename First, typename... Rest>
		struct FirstArgMatches<Target, First, Rest...> : std::is_same<std::remove_cvref_t<First>, Target>
		{
		};

		template <typename Target, typename... Args>
		inline constexpr bool firstArgMatches_v = FirstArgMatches<Target, Args...>::value;
	} // namespace internal

	class SceneManager
	{
	private:
		SceneManager();

	public:
		~SceneManager();

		Scene* getCurrentScene();

		void setPhysicsSettings(const PhysicsSettings& settings)
		{
			m_physicsSettings = settings;
		}
		const PhysicsSettings& getPhysicsSettings() const
		{
			return m_physicsSettings;
		}

		void setAssetsPath(const std::string& path)
		{
			m_assetsPath = path;
		}

		static SceneManager& getInstance()
		{
			static SceneManager _instance;
			return _instance;
		};

		// =====================================================================
		// Global state registration -- must be called before loading any scene.
		//
		// Registered global states are moved into the active scene's Registry
		// on scene load and returned to SceneManager when the scene is unloaded.
		// =====================================================================

		// Value / C++20 designated-initializer registration (deduces T when omitted):
		//   sceneManager.registerGlobalState<GolfingProgress>({ .level = 1 });
		//   sceneManager.registerGlobalState<LaunchConfig>({ .mobileMode = true }, SnapshotMode::Skip);
		//   sceneManager.registerGlobalState(myState);
		template <typename T>
			requires(!std::same_as<std::remove_cvref_t<T>, SnapshotMode> && !std::is_void_v<std::remove_cvref_t<T>> &&
					 !std::is_array_v<std::remove_cvref_t<T>> && !std::is_function_v<std::remove_cvref_t<T>> &&
					 std::constructible_from<std::remove_cvref_t<T>, T &&>)
		std::remove_cvref_t<T>& registerGlobalState(T&& value, SnapshotMode snapshotMode = SnapshotMode::Include)
		{
			return registerGlobalStateImpl<std::remove_cvref_t<T>>(snapshotMode, std::forward<T>(value));
		}

		// Explicit-type lvalue copy registration with optional SnapshotMode.
		template <typename T>
			requires(!std::is_reference_v<T> && !std::same_as<std::remove_cvref_t<T>, SnapshotMode> &&
					 !std::is_void_v<std::remove_cvref_t<T>> && !std::is_array_v<std::remove_cvref_t<T>> &&
					 !std::is_function_v<std::remove_cvref_t<T>> &&
					 std::constructible_from<std::remove_cvref_t<T>, const std::remove_cvref_t<T>&>)
		std::remove_cvref_t<T>& registerGlobalState(const std::type_identity_t<std::remove_cvref_t<T>>& value,
													SnapshotMode snapshotMode = SnapshotMode::Include)
		{
			return registerGlobalStateImpl<std::remove_cvref_t<T>>(snapshotMode, value);
		}

		// In-place construction with explicit SnapshotMode first (supports non-movable types).
		template <typename T, typename... Args>
			requires(!std::is_void_v<std::remove_cvref_t<T>> && !std::is_array_v<std::remove_cvref_t<T>> &&
					 !std::is_function_v<std::remove_cvref_t<T>> &&
					 std::is_constructible_v<std::remove_cvref_t<T>, Args...>)
		std::remove_cvref_t<T>& registerGlobalState(SnapshotMode snapshotMode, Args&&... args)
		{
			return registerGlobalStateImpl<std::remove_cvref_t<T>>(snapshotMode, std::forward<Args>(args)...);
		}

		// In-place construction with default SnapshotMode::Include (default-init, multi-arg, or non-movable types).
		template <typename T, typename... Args>
			requires(!std::is_void_v<std::remove_cvref_t<T>> && !std::is_array_v<std::remove_cvref_t<T>> &&
					 !std::is_function_v<std::remove_cvref_t<T>> &&
					 !internal::firstArgMatches_v<SnapshotMode, Args...> &&
					 !(sizeof...(Args) == 1 && internal::firstArgMatches_v<std::remove_cvref_t<T>, Args...>) &&
					 std::is_constructible_v<std::remove_cvref_t<T>, Args...>)
		std::remove_cvref_t<T>& registerGlobalState(Args&&... args)
		{
			return registerGlobalStateImpl<std::remove_cvref_t<T>>(SnapshotMode::Include, std::forward<Args>(args)...);
		}

		// Returns the registered global state of type T, forwarding to the active scene's
		// Registry when a scene is loaded so the returned data is never stale.
		template <typename T> std::remove_reference_t<T>* getGlobalState()
		{
			if (currentScene)
				return currentScene->m_registry.getGlobalState<T>();
			return m_globalStates.get<T>();
		}

		template <typename T> const std::remove_reference_t<T>* getGlobalState() const
		{
			if (currentScene)
				return currentScene->m_registry.getGlobalState<T>();
			return m_globalStates.get<T>();
		}

		template <typename T> bool hasGlobalState() const
		{
			if (currentScene)
				return currentScene->m_registry.hasGlobalState<T>();
			return m_globalStates.has<T>();
		}

		bool areGlobalStatesLocked() const noexcept
		{
			return m_globalStatesLocked;
		}

		void loadNextScene();

		template <typename T> void registerScene(const std::string& sceneName, const std::string& sceneFilePath = "");

		void loadScene(const std::string& sceneName);
		void loadScene(int idx);

		// Destroys the active scene (if any) and reclaims global states back into SceneManager.
		void unloadCurrentScene();

		// Unloads any active scene, clears all registered global states, and unlocks registration.
		// Intended for tests that reuse SceneManager::getInstance().
		void resetGlobalStates();

		// Unloads any active scene and clears all registered scene factories.
		// Intended for tests that reuse SceneManager::getInstance().
		void clearScenes();

	private:
		template <typename StateType, typename... Args>
		StateType& registerGlobalStateImpl(SnapshotMode snapshotMode, Args&&... args)
		{
			WEIRD_ASSERT(!m_globalStatesLocked,
						 "Global states must be registered in SceneManager before loading a scene.");
			if (m_globalStatesLocked)
			{
				Logger::error("[SceneManager] Cannot register global state '" +
							  internal::demangleTypeName<StateType>() + "' after a scene has been loaded.");
				if (StateType* existing = getGlobalState<StateType>())
				{
					return *existing;
				}
				static std::unique_ptr<SceneStateHolder<StateType>> dummy;
				dummy = std::make_unique<SceneStateHolder<StateType>>(std::forward<Args>(args)...);
				return dummy->value;
			}
			return m_globalStates.emplaceWithMode<StateType>(snapshotMode, std::forward<Args>(args)...);
		}

		std::map<std::string, std::function<std::unique_ptr<Scene>()>> sceneFactories;
		std::vector<std::string> names;
		StateTable<GlobalStateTag> m_globalStates;
		std::unique_ptr<Scene> currentScene;

		int currentSceneIdx = -1;
		std::optional<int> pendingSceneIdx;
		bool m_globalStatesLocked = false;
		PhysicsSettings m_physicsSettings;
		std::string m_assetsPath;
	};

	template <typename T>
	void SceneManager::registerScene(const std::string& sceneName, const std::string& sceneFilePath)
	{
		static_assert(std::is_base_of<Scene, T>::value, "T must derive from Scene");

		if (sceneFactories.find(sceneName) == sceneFactories.end())
		{
			names.push_back(sceneName);
		}
		sceneFactories[sceneName] = [this, sceneName, sceneFilePath]()
		{
			auto scene = std::make_unique<T>();
			scene->setName(sceneName);
			if (!sceneFilePath.empty())
			{
				if (sceneFilePath.ends_with(".weirdsnap"))
				{
					scene->setSnapshotFilePath(sceneFilePath);
				}
				else
				{
					scene->setSceneFilePath(sceneFilePath);
				}
			}
			return scene;
		};
	}

} // namespace WeirdEngine
