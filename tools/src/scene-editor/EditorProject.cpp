#include "scene-editor/EditorProject.h"

#include "ToolsSession.h"
#include "weird-engine/Logger.h"

#include <algorithm>
#include <cctype>

namespace WeirdEngine::Tools::SceneEd
{
	bool EditorProject::isOpen() const
	{
		return !m_projectRoot.empty() && std::filesystem::exists(m_assetsPath);
	}

	bool EditorProject::open(const std::filesystem::path& projectDir)
	{
		std::error_code ec;
		if (!std::filesystem::exists(projectDir, ec) || !std::filesystem::is_directory(projectDir, ec))
		{
			Logger::error("[EditorProject] Directory does not exist: " + projectDir.string());
			return false;
		}

		bool hasAssets = false;
		std::string resolvedRoot = ToolsSession::resolveProjectFolder(projectDir.string(), &hasAssets);
		std::filesystem::path rootPath = resolvedRoot.empty() ? projectDir : std::filesystem::path(resolvedRoot);
		std::filesystem::path assets = rootPath / "assets";
		if (!hasAssets)
		{
			std::filesystem::create_directories(assets, ec);
		}

		std::string canon = ToolsSession::normalizePath(rootPath.string());
		m_projectRoot = canon.empty() ? rootPath : std::filesystem::path(canon);
		m_assetsPath = m_projectRoot / "assets";
		Logger::log("[EditorProject] Opened project at " + m_projectRoot.string());

		ToolsSession::getInstance().setActiveProjectRoot(m_projectRoot.string());
		ToolsSession::getInstance().addRecentProject(m_projectRoot.string());
		scanAssets();
		return true;
	}

	void EditorProject::close()
	{
		m_projectRoot.clear();
		m_assetsPath.clear();
		m_scenes.clear();
		m_clusters.clear();
		m_shapes.clear();
		m_allAssets.clear();
		m_folders.clear();
	}

	void EditorProject::scanAssets()
	{
		m_scenes.clear();
		m_clusters.clear();
		m_shapes.clear();
		m_allAssets.clear();
		m_folders.clear();

		if (!isOpen())
		{
			return;
		}

		std::error_code ec;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(m_assetsPath, ec))
		{
			if (entry.is_directory(ec))
			{
				std::string rel = std::filesystem::relative(entry.path(), m_assetsPath, ec).generic_string();
				if (!rel.empty() && rel != ".")
				{
					m_folders.push_back(std::move(rel));
				}
				continue;
			}
			if (!entry.is_regular_file(ec))
			{
				continue;
			}

			AssetInfo info;
			info.fullPath = entry.path();
			info.relativePath = std::filesystem::relative(entry.path(), m_assetsPath, ec).generic_string();
			info.fileName = entry.path().filename().string();
			info.stem = entry.path().stem().string();
			info.fileSize = entry.file_size(ec);

			std::string ext = entry.path().extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(),
						   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

			if (ext == ".weirdscene")
			{
				info.type = AssetInfo::Type::Scene;
				m_scenes.push_back(info);
			}
			else if (ext == ".weirdcluster")
			{
				info.type = AssetInfo::Type::Cluster;
				m_clusters.push_back(info);
			}
			else if (ext == ".weirdshape")
			{
				info.type = AssetInfo::Type::CustomShape;
				m_shapes.push_back(info);
			}
			else if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp")
			{
				info.type = AssetInfo::Type::Texture;
			}
			else if (ext == ".wav" || ext == ".ogg" || ext == ".mp3")
			{
				info.type = AssetInfo::Type::Audio;
			}

			m_allAssets.push_back(info);
		}

		auto sortAssetsByRelPath = [](std::vector<AssetInfo>& list)
		{
			auto toLower = [](const std::string& s)
			{
				std::string out = s;
				std::transform(out.begin(), out.end(), out.begin(),
							   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				return out;
			};
			std::sort(list.begin(), list.end(),
					  [&](const AssetInfo& a, const AssetInfo& b)
					  {
						  const std::string la = toLower(a.relativePath);
						  const std::string lb = toLower(b.relativePath);
						  if (la != lb)
						  {
							  return la < lb;
						  }
						  return a.relativePath < b.relativePath;
					  });
		};
		sortAssetsByRelPath(m_scenes);
		sortAssetsByRelPath(m_clusters);
		sortAssetsByRelPath(m_shapes);
		sortAssetsByRelPath(m_allAssets);

		auto toLower = [](const std::string& s)
		{
			std::string out = s;
			std::transform(out.begin(), out.end(), out.begin(),
						   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return out;
		};
		std::sort(m_folders.begin(), m_folders.end(),
				  [&](const std::string& a, const std::string& b)
				  {
					  const std::string la = toLower(a);
					  const std::string lb = toLower(b);
					  return (la != lb) ? (la < lb) : (a < b);
				  });

		Logger::log("[EditorProject] Scanned: " + std::to_string(m_scenes.size()) + " scenes, " +
					std::to_string(m_clusters.size()) + " clusters, " + std::to_string(m_shapes.size()) + " shapes.");
	}

	std::vector<std::string> EditorProject::getRecentProjects() const
	{
		return ToolsSession::getInstance().getRecentPathsByType(RecentItemType::Project);
	}

	const std::string& EditorProject::getLastProject() const
	{
		return ToolsSession::getInstance().getActiveProjectRoot();
	}

	std::string EditorProject::getRelativeAssetPath(const std::string& fullOrRelPath) const
	{
		std::error_code ec;
		std::filesystem::path p(fullOrRelPath);
		if (p.is_absolute())
		{
			return std::filesystem::relative(p, m_assetsPath, ec).generic_string();
		}
		return fullOrRelPath;
	}

	std::string EditorProject::getFullAssetPath(const std::string& relativePath) const
	{
		std::filesystem::path p(relativePath);
		if (p.is_absolute())
		{
			return relativePath;
		}
		return (m_assetsPath / p).generic_string();
	}

	void EditorProject::openFolderDialog()
	{
		std::string defaultLoc =
			ToolsSession::getDefaultProjectBrowseDirectory(isOpen() ? m_projectRoot.string() : std::string());
		m_folderDialogs.openFolderWith(
			0, [defaultLoc](SDL_DialogFileCallback cb, void* ud)
			{ ToolsSession::showOpenFolderDialog(cb, ud, defaultLoc, "Select Weird Engine Project Folder"); });
	}

	void EditorProject::pollDialogs()
	{
		for (auto& res : m_folderDialogs.drain())
		{
			if (!res.cancelled && !res.path.empty())
			{
				open(res.path);
			}
		}
	}

	void EditorProject::loadConfig()
	{
		ToolsSession::getInstance().loadConfig();
	}

	void EditorProject::saveConfig()
	{
		ToolsSession::getInstance().saveConfig();
	}
} // namespace WeirdEngine::Tools::SceneEd
