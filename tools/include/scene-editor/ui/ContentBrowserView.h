#pragma once

#include "scene-editor/core/EditorContext.h"
#include <filesystem>
#include <functional>
#include <string>

namespace WeirdEngine::Tools::SceneEd
{
	class SceneOperations;
	class ExternalToolsManager;

	class ContentBrowserView
	{
	public:
		void renderScenesTab(EditorContext& ctx, SceneOperations& sceneOps);
		void renderAssetBrowserTab(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr);
		void renderModals(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr);

	private:
		bool relocateAssetFile(const std::filesystem::path& srcPath, const std::filesystem::path& dstPath,
							   EditorContext& ctx, SceneOperations& sceneOps);
		void moveAssetToFolder(const std::filesystem::path& srcPath, const std::string& targetRelFolder,
							   EditorContext& ctx, SceneOperations& sceneOps);
		void renameAsset(const std::filesystem::path& srcPath, const std::string& newStem, EditorContext& ctx,
						 SceneOperations& sceneOps);
		bool renameFolder(const std::string& srcRelFolder, const std::string& newName, EditorContext& ctx,
						  SceneOperations& sceneOps);
		void renderFolderTreeBrowser(
			EditorContext& ctx, SceneOperations& sceneOps, const char* childId, const char* treeId,
			const char* rootMenuId, const char* searchBuf, const std::function<bool(const AssetInfo&)>& typeFilter,
			const std::function<void()>& renderRootMenuExtras,
			const std::function<void(const AssetInfo&, const std::function<void(const AssetInfo&)>&)>& renderFileRow,
			float reservedBottomHeight = 0.0f);
		void renderDeleteButton(const AssetInfo& asset, const std::string& tooltipPath);
		void renderMoveToFolderSubmenu(const AssetInfo& asset, const EditorContext& ctx,
									   std::function<void(const std::filesystem::path&, const std::string&)> onMove);
		void renderSearchAndRefreshRow(EditorContext& ctx, SceneOperations& sceneOps, const char* inputId,
									   const char* hint, char* searchBuf, size_t searchBufSize);

		bool m_openDeleteAssetModal = false;
		std::filesystem::path m_pendingDeleteAssetPath;
		std::string m_pendingDeleteAssetLabel;

		bool m_openRenameAssetModal = false;
		std::filesystem::path m_pendingRenameAssetPath;
		char m_renameAssetBuf[128] = "";

		bool m_openRenameFolderModal = false;
		std::string m_pendingRenameFolderRel;
		char m_renameFolderBuf[128] = "";

		bool m_openNewFolderModal = false;
		std::string m_newFolderParentRel;
		char m_newFolderNameBuf[128] = "";
	};
} // namespace WeirdEngine::Tools::SceneEd
