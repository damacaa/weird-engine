
#include <iostream>

#include <weird-engine.h>

#include "Fire.h"
#include "Lines.h"
#include "Water.h"

int main(int argc, char* argv[])
{
	SceneManager& sceneManager = SceneManager::getInstance();
	sceneManager.registerScene<FireScene>("fire");
	sceneManager.registerScene<LinesScene>("lines");
	sceneManager.registerScene<WaterScene>("water");

	DisplaySettings displaySettings{};
	displaySettings.width = 800;
	displaySettings.height = 800;
	displaySettings.fullscreen = false;
	displaySettings.internalResolutionScale = 1.0f;
	displaySettings.worldSmoothFactor = 0.0f;
	displaySettings.vSyncEnabled = true;

	displaySettings.postProcess.enableDithering = true;
	displaySettings.postProcess.ditheringColorCount = 4;
	displaySettings.postProcess.ditheringSpread = 0.3f;
	displaySettings.postProcess.bloom.enabled = false;

	PhysicsSettings physicsSettings{};

	WeirdAudio::AudioSettings audioSettings{};
	audioSettings.mute = true;

	start(sceneManager, displaySettings, physicsSettings, audioSettings, argc, argv);
}