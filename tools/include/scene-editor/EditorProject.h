#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "shared/AsyncFileDialog.h"

namespace WeirdEngine::Tools::SceneEd
{
	struct AssetInfo
	{
		enum class Type
		{
			Scene,
			Cluster,
			CustomShape,
			Texture,
			Audio,
			Other
		};

		std::filesystem::path fullPath;
		std::string relativePath;
		std::string fileName;
		std::string stem;
		Type type = Type::Other;
		uintmax_t fileSize = 0;
	};

	class EditorProject
	{
	public:
		EditorProject() = default;
		~EditorProject() = default;

		bool isOpen() const;
		const std::filesystem::path& getRoot() const
		{
			return m_projectRoot;
		}
		const std::filesystem::path& getAssetsPath() const
		{
			return m_assetsPath;
		}

		bool open(const std::filesystem::path& projectDir);
		void close();
		void scanAssets();

		const std::vector<AssetInfo>& getScenes() const
		{
			return m_scenes;
		}
		const std::vector<AssetInfo>& getClusters() const
		{
			return m_clusters;
		}
		const std::vector<AssetInfo>& getCustomShapes() const
		{
			return m_shapes;
		}
		const std::vector<AssetInfo>& getAllAssets() const
		{
			return m_allAssets;
		}
		const std::vector<std::string>& getFolders() const
		{
			return m_folders;
		}

		std::vector<std::string> getRecentProjects() const;
		const std::string& getLastProject() const;

		std::string getRelativeAssetPath(const std::string& fullOrRelPath) const;
		std::string getFullAssetPath(const std::string& relativePath) const;

		void openFolderDialog();
		void pollDialogs();

		void loadConfig();
		void saveConfig();

	private:
		std::filesystem::path m_projectRoot;
		std::filesystem::path m_assetsPath;
		std::vector<AssetInfo> m_scenes;
		std::vector<AssetInfo> m_clusters;
		std::vector<AssetInfo> m_shapes;
		std::vector<AssetInfo> m_allAssets;
		std::vector<std::string> m_folders;

		Shared::AsyncFileDialogQueue<int> m_folderDialogs;
	};
} // namespace WeirdEngine::Tools::SceneEd
