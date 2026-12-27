#pragma once

#include "scene-editor/core/EditorContext.h"
#include <filesystem>
#include <string>

namespace WeirdEngine::Tools::SceneEd
{
	class SceneOperations;
	class ExternalToolsManager;

	class ContentBrowserView
	{
	public:
		void renderAssetBrowserTab(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr);

	private:
		bool relocateAssetFile(const std::filesystem::path& srcPath, const std::filesystem::path& dstPath,
							   EditorContext& ctx, SceneOperations& sceneOps);
		void moveAssetToFolder(const std::filesystem::path& srcPath, const std::string& targetRelFolder,
							   EditorContext& ctx, SceneOperations& sceneOps);
		void renameAsset(const std::filesystem::path& srcPath, const std::string& newStem, EditorContext& ctx,
						 SceneOperations& sceneOps);

		bool m_openDeleteAssetModal = false;
		std::filesystem::path m_pendingDeleteAssetPath;
		std::string m_pendingDeleteAssetLabel;

		bool m_openRenameAssetModal = false;
		std::filesystem::path m_pendingRenameAssetPath;
		char m_renameAssetBuf[128] = "";

		bool m_openNewFolderModal = false;
		std::string m_newFolderParentRel;
		char m_newFolderNameBuf[128] = "";
	};
} // namespace WeirdEngine::Tools::SceneEd
