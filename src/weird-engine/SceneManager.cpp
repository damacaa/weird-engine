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
		if (!currentScene)
			return;

		// Main-thread cleanup hook. Global state stays inside currentScene->m_registry
		// so onDestroy / destroy systems can read or mutate it before reclamation.
		currentScene->destroy();
		m_globalStates = currentScene->m_registry.releaseGlobalStates();
		currentScene = nullptr;
	}

	void SceneManager::resetGlobalStates()
	{
		unloadCurrentScene();
		m_globalStates.clear();
		m_globalStatesLocked = false;
	}

	Scene* SceneManager::getCurrentScene()
	{
		if (currentSceneIdx != targetSceneIdx)
		{
			loadScene(targetSceneIdx);
		}

		return currentScene.get();
	}

	void SceneManager::loadNextScene()
	{
		targetSceneIdx = (currentSceneIdx + 1) % sceneFactories.size();
	}

	void SceneManager::loadScene(const std::string& sceneName)
	{
		if (sceneFactories.find(sceneName) == sceneFactories.end())
		{
			WeirdEngine::Logger::error("loadScene failed: scene not found: " + sceneName);
			return;
		}

		// Keep the current/target indices in sync so a later loadNextScene()
		// cycles from the scene that is actually loaded.
		auto it = std::find(names.begin(), names.end(), sceneName);
		if (it != names.end())
		{
			currentSceneIdx = static_cast<int>(it - names.begin());
			targetSceneIdx = currentSceneIdx;
		}

		unloadCurrentScene();

		m_globalStatesLocked = true;
		currentScene = sceneFactories[sceneName](); // Instantiate the scene
		currentScene->m_registry.adoptGlobalStates(std::move(m_globalStates));
		currentScene->m_services.resources().setAssetsBasePath(m_assetsPath);
		currentScene->start();
#if defined(WEIRD_DEBUG)
		WeirdEngine::Logger::log("Changed to " + sceneName + " scene");
#endif
	}

	void SceneManager::loadScene(int idx)
	{
		if (idx < 0 || idx >= static_cast<int>(names.size()))
		{
			WeirdEngine::Logger::error("loadScene failed: scene index out of range: " + std::to_string(idx));
			return;
		}
		currentSceneIdx = idx;
		targetSceneIdx = idx;
		loadScene(names[idx]);
	}

} // namespace WeirdEngine
