#pragma once

#include "GlobalSystems.h"
#include <weird-engine.h>

class EmptyDebugScene : public WeirdEngine::Scene2D
{
public:
	EmptyDebugScene()
	{
		addStartSystem(GlobalSystems::enableDebugOptionsSystem);
		addUpdateSystem(GlobalSystems::sceneControlSystem);
	}
};
