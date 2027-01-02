#pragma once

#include "scene-editor/core/EditorContext.h"

namespace WeirdEngine::Tools::SceneEd
{
	class SceneOperations;

	class ViewportInteraction
	{
	public:
		void handleHotkeys(EditorContext& ctx, SceneOperations& sceneOps);
		void handleCustomUIShortcuts(EditorContext& ctx, SceneOperations& sceneOps);
		void handleCameraInput(EditorContext& ctx);
		void handleArrowKeyNudge(EditorContext& ctx, SceneOperations& sceneOps);
		void zoomCamera(EditorContext& ctx, float steps);
		void panCamera(EditorContext& ctx, vec2 screenDelta);
		void resetCamera(EditorContext& ctx);
		vec2 getMouseWorld(EditorContext& ctx);
		void handleViewportMouseInput(EditorContext& ctx, SceneOperations& sceneOps);
		void renderViewportOverlays(EditorContext& ctx, SceneOperations& sceneOps);

		void renderBottomToolbar(EditorContext& ctx, SceneOperations& sceneOps);
		void renderViewportDropTarget(EditorContext& ctx, SceneOperations& sceneOps);
		void renderViewportContextMenu(EditorContext& ctx, SceneOperations& sceneOps);
		void renderProjectModal(EditorContext& ctx, SceneOperations& sceneOps);
	};
} // namespace WeirdEngine::Tools::SceneEd
