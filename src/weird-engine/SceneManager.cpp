#include "weird-engine/SceneManager.h"

#include <algorithm>

namespace WeirdEngine
{
	SceneManager::SceneManager()
	{
		Scene::registerBuiltinSDFs();
	}

	SceneManager::~SceneManager()
	{
		// Reclaim global states and destroy the active scene before clearing
		// global state storage so scene teardown never runs after global state cleanup.
		if (currentScene)
		{
			m_globalStates = currentScene->m_registry.releaseGlobalStates();
			currentScene.reset();
		}
		m_globalStates.clear();
	}

	void SceneManager::unloadCurrentScene()
	{
		pendingSceneIdx.reset();
		if (!currentScene)
		{
			currentSceneIdx = -1;
			return;
		}

		// Main-thread cleanup hook. Global state stays inside currentScene->m_registry
		// so onDestroy / destroy systems can read or mutate it before reclamation.
		currentScene->destroy();
		m_globalStates = currentScene->m_registry.releaseGlobalStates();
		currentScene = nullptr;
		currentSceneIdx = -1;
	}

	void SceneManager::resetGlobalStates()
	{
		unloadCurrentScene();
		m_globalStates.clear();
		m_globalStatesLocked = false;
	}

	void SceneManager::clearScenes()
	{
		unloadCurrentScene();
		sceneFactories.clear();
		names.clear();
	}

	Scene* SceneManager::getCurrentScene()
	{
		if (pendingSceneIdx.has_value())
		{
			const int nextIdx = *pendingSceneIdx;
			pendingSceneIdx.reset();
			loadScene(nextIdx);
		}

		return currentScene.get();
	}

	void SceneManager::loadNextScene()
	{
		if (names.empty())
		{
			WeirdEngine::Logger::error("loadNextScene failed: no scenes registered");
			return;
		}

		pendingSceneIdx = (currentSceneIdx + 1) % static_cast<int>(names.size());
	}

	void SceneManager::loadScene(const std::string& sceneName)
	{
		auto factoryIt = sceneFactories.find(sceneName);
		if (factoryIt == sceneFactories.end())
		{
			WeirdEngine::Logger::error("loadScene failed: scene not found: " + sceneName);
			return;
		}

		// Copy name and factory before unloading currentScene in case sceneName
		// aliases storage owned by the outgoing scene.
		const std::string targetName = sceneName;
		auto factory = factoryIt->second;
		int nextIdx = -1;
		auto nameIt = std::find(names.begin(), names.end(), targetName);
		if (nameIt != names.end())
		{
			nextIdx = static_cast<int>(nameIt - names.begin());
		}

		unloadCurrentScene();

		// Keep the current index in sync so a later loadNextScene()
		// cycles from the scene that is actually loaded.
		currentSceneIdx = nextIdx;

		m_globalStatesLocked = true;
		currentScene = factory(); // Instantiate the scene
		currentScene->m_registry.adoptGlobalStates(std::move(m_globalStates));
		currentScene->m_services.resources().setAssetsBasePath(m_assetsPath);
		currentScene->start();
#if defined(WEIRD_DEBUG)
		WeirdEngine::Logger::log("Changed to " + targetName + " scene");
#endif
	}

	void SceneManager::loadScene(int idx)
	{
		if (idx < 0 || idx >= static_cast<int>(names.size()))
		{
			WeirdEngine::Logger::error("loadScene failed: scene index out of range: " + std::to_string(idx));
			return;
		}
		loadScene(names[idx]);
	}

} // namespace WeirdEngine
