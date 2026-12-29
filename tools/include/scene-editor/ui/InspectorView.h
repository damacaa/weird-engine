#pragma once

#include "scene-editor/core/EditorContext.h"
#include "scene-editor/ui/AssetPreviewRenderer.h"

namespace WeirdEngine::Tools::SceneEd
{
	class SceneOperations;
	class ExternalToolsManager;

	class InspectorView
	{
	public:
		void renderInspector(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr);
		void releaseResources();

	private:
		void renderAssetInspector(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr);
		void renderGroupInspector(EditorContext& ctx, SceneOperations& sceneOps);
		void renderMultiSelectionInspector(EditorContext& ctx, SceneOperations& sceneOps);
		void renderClusterInspector(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr);
		void renderEntityInspector(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr);

		AssetPreviewRenderer m_assetPreview;
		bool m_showClusterPreviewOverlay = true;
		std::string m_activeSongAssetNorm;
	};
} // namespace WeirdEngine::Tools::SceneEd
