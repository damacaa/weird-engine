#include <weird-engine.h>

#include "AquariumScene.h"
#include "CollisionHandling.h"
#include "CollisionScene.h"
#include "DestroyScene.h"
#include "ImageScene.h"
#include "InstrumentScene.h"
#include "LifeScene.h"
#include "MenuScene.h"
#include "MusicScene.h"
#include "PlatformerScene.h"
#include "RopeScene.h"
#include "ShapesCombinations.h"
#include "TetrominoScene.h"
#include "ThrustScene.h"
#include "UiScene.h"

#include "weird-renderer/core/Display.h"

using namespace WeirdEngine;

class EmptyDebugScene : public WeirdEngine::Scene2D
{
private:
public:
	EmptyDebugScene()
	{
		addStartSystem(GlobalSystems::enableDebugOptionsSystem);
		addUpdateSystem(GlobalSystems::sceneControlSystem);
	}
};

int main(int argc, char* argv[])
{
	SceneManager& sceneManager = SceneManager::getInstance();

	sceneManager.registerScene<MenuScene>("menu");
	sceneManager.registerScene<ShapeCombinationsScene>("shapes");
	sceneManager.registerScene<RopeScene>("rope");
	sceneManager.registerScene<MusicScene>("music");
	sceneManager.registerScene<InstrumentScene>("instruments");
	sceneManager.registerScene<LifeScene>("life");
	sceneManager.registerScene<PlatformerScene>("platformer", ASSETS_PATH "platformer_world.weirdscene");
	sceneManager.registerScene<ThrustScene>("thrust", ASSETS_PATH "space.weirdscene");
	// sceneManager.registerScene<UiScene>("ui"); // TODO: fix AI slop
	sceneManager.registerScene<CollisionScene>("collisions");
	sceneManager.registerScene<ImageScene>("image");
	sceneManager.registerScene<TetrominoScene>("tetrominoes");
	sceneManager.registerScene<EmptyDebugScene>("empty", ASSETS_PATH "tests/example.weirdscene");

	// sceneManager.registerScene<CollisionHandlingScene>("collision-handling");

	// Stress tests / benchmarks (commented out due to runtime shader rebuild overhead)
	sceneManager.registerScene<DestroyScene>("destroy-test");

	sceneManager.registerScene<AquariumScene>("aquarium", ASSETS_PATH "aquarium.weirdscene");

	DisplaySettings displaySettings{};
	displaySettings.width = 800;
	displaySettings.height = 800;
	displaySettings.fullscreen = false;
	displaySettings.distanceSampleScale = 1.0f;
	displaySettings.uiSmoothFactor = 10.0f;
	displaySettings.disableRenderingWhenUnfocused = true;

	PhysicsSettings physicsSettings{};

	WeirdAudio::AudioSettings audioSettings{};
	audioSettings.mute = false;

#if defined(ANBERNIC) || defined(WEIRD_USE_FBDEV_EGL) || defined(__aarch64__) || defined(__arm__)

	displaySettings.width = 640;
	displaySettings.height = 480;
	displaySettings.fullscreen = true;
	displaySettings.distanceSampleScale = 0.5f;
	displaySettings.internalResolutionScale = 0.5f;
	displaySettings.enableMaterialBlending = true;

#endif

	start(sceneManager, displaySettings, physicsSettings, audioSettings, argc, argv);
}