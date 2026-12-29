#include "shape-editor/services/EditorFileManager.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_set>

#include "shape-editor/model/NodeGraphSerializer.h"
#include <weird-engine/CompactJson.h>
#include <weird-engine/Logger.h>

#ifndef WEIRD_TOOLS_SHAPE_EDITOR_ONLY
#include "ToolsSession.h"
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace WeirdEngine::Tools::ShapeEd
{
#ifdef __EMSCRIPTEN__
	namespace
	{
		constexpr const char* WEB_UPLOAD_PATH = "/sdf_editor_uploaded_graph.weirdshape";
		constexpr const char* WEB_DOWNLOAD_FILE = "shape.weirdshape";
	} // namespace
#endif

	EditorFileManager::EditorFileManager()
	{
		loadRecentFiles();
	}

	bool EditorFileManager::saveGraph(const NodeGraph& graph)
	{
#ifdef __EMSCRIPTEN__
		saveGraphToWeb(graph);
		return true;
#else
		if (m_currentFilePath.empty())
		{
			openSaveFileDialog();
			return false;
		}
		return saveGraphToFile(graph, m_currentFilePath);
#endif
	}

	const std::string& EditorFileManager::getCurrentFilePath() const
	{
		return m_currentFilePath;
	}

	void EditorFileManager::setCurrentFilePath(const std::string& path)
	{
		m_currentFilePath = path;
	}

	bool EditorFileManager::hasCurrentFilePath() const
	{
		return !m_currentFilePath.empty();
	}

	void EditorFileManager::openSaveFileDialog()
	{
#ifdef __EMSCRIPTEN__
		m_webSaveRequested = true;
#else
		std::string defaultName = m_currentFilePath;
		if (defaultName.empty())
		{
#ifndef WEIRD_TOOLS_SHAPE_EDITOR_ONLY
			const std::string& activeProject = ToolsSession::getInstance().getActiveProjectRoot();
			if (!activeProject.empty() && std::filesystem::exists(std::filesystem::path(activeProject) / "assets"))
			{
				defaultName = (std::filesystem::path(activeProject) / "assets" / "shape.weirdshape").string();
			}
			else
#endif
			{
				defaultName = "shape.weirdshape";
			}
		}
		m_fileDialogs.saveFile(FileDialogTag::SaveShape, {{"Weird Shape (*.weirdshape)", "weirdshape"}}, defaultName);
#endif
	}

	void EditorFileManager::openLoadFileDialog()
	{
#ifdef __EMSCRIPTEN__
		m_webLoadRequested = true;
#else
		std::string defaultDir;
		if (!m_currentFilePath.empty())
		{
			defaultDir = std::filesystem::path(m_currentFilePath).parent_path().string();
		}
#ifndef WEIRD_TOOLS_SHAPE_EDITOR_ONLY
		else
		{
			const std::string& activeProject = ToolsSession::getInstance().getActiveProjectRoot();
			if (!activeProject.empty() && std::filesystem::exists(std::filesystem::path(activeProject) / "assets"))
			{
				defaultDir = (std::filesystem::path(activeProject) / "assets").string();
			}
		}
#endif
		m_fileDialogs.openFile(FileDialogTag::OpenShape, {{"Weird Shape (*.weirdshape)", "weirdshape"}}, defaultDir);
#endif
	}

	bool EditorFileManager::saveGraphToFile(const NodeGraph& graph, const std::string& path)
	{
		std::string finalPath = path;
		if (finalPath.find('.') == std::string::npos)
		{
			finalPath += ".weirdshape";
		}
		std::ofstream f(finalPath);
		if (!f.is_open())
		{
			Logger::error("Failed to open file for writing: " + finalPath);
			return false;
		}
		f << WeirdEngine::dumpCompactJson(NodeGraphSerializer::serialize(graph), 2);
		const bool sameSuppressedFile = (m_suppressRecentForCurrentFile && finalPath == m_currentFilePath);
		m_currentFilePath = finalPath;
		if (!sameSuppressedFile)
		{
			m_suppressRecentForCurrentFile = false;
			addRecentFile(finalPath);
		}
		Logger::log("Saved graph to " + finalPath);
		return true;
	}

	bool EditorFileManager::loadGraphFromFile(NodeGraph& graph, const std::string& path, bool addToRecent)
	{
		std::ifstream f(path);
		if (!f.is_open())
		{
			Logger::error("Failed to open file for reading: " + path);
			return false;
		}
		try
		{
			json j;
			f >> j;
			if (NodeGraphSerializer::deserialize(graph, j))
			{
				m_currentFilePath = path;
				m_suppressRecentForCurrentFile = !addToRecent;
				if (addToRecent)
				{
					addRecentFile(path);
				}
				Logger::log("Loaded graph from " + path);
				return true;
			}
			Logger::error("Failed to deserialize graph from " + path);
		}
		catch (const std::exception& e)
		{
			Logger::error("Failed to parse JSON file " + path + ": " + e.what());
		}
		return false;
	}

#ifdef __EMSCRIPTEN__
	void EditorFileManager::requestWebFileLoad()
	{
		EM_ASM(
			{
				var input = document.createElement('input');
				input.type = 'file';
				input.accept = '.weirdshape';
				input.style.display = 'none';
				document.body.appendChild(input);
				input.addEventListener(
					'change', function() {
						var file = input.files && input.files[0];
						if (!file)
						{
							document.body.removeChild(input);
							return;
						}
						var reader = new FileReader();
						reader.onload = function()
						{
							try
							{
								FS.writeFile(UTF8ToString($0), reader.result);
								Module.__sdfGraphPicked = true;
							}
							catch (error)
							{
								console.error('SDF editor: failed to stage picked graph: ' + error);
							}
							document.body.removeChild(input);
						};
						reader.onerror = function()
						{
							console.error('SDF editor: failed to read picked graph file');
							document.body.removeChild(input);
						};
						reader.readAsText(file);
					});
				input.click();
			},
			WEB_UPLOAD_PATH);
	}

	void EditorFileManager::saveGraphToWeb(const NodeGraph& graph)
	{
		std::string jsonText = WeirdEngine::dumpCompactJson(NodeGraphSerializer::serialize(graph), 2);
		EM_ASM(
			{
				var blob = new Blob([UTF8ToString($0)],
									{
										type:
											'application/json'
									});
				var url = URL.createObjectURL(blob);
				var link = document.createElement('a');
				link.href = url;
				link.download = UTF8ToString($1);
				document.body.appendChild(link);
				link.click();
				document.body.removeChild(link);
				URL.revokeObjectURL(url);
			},
			jsonText.c_str(), WEB_DOWNLOAD_FILE);
		Logger::log(std::string("Graph downloaded as ") + WEB_DOWNLOAD_FILE);
	}
#endif

	void EditorFileManager::pollFileActions(NodeGraph& graph, bool& outDirty, bool& outSyncPositions, bool* outDidLoad,
											bool* outDidSave, bool* outSaveCancelled)
	{
		if (outDidLoad)
			*outDidLoad = false;
		if (outDidSave)
			*outDidSave = false;
		if (outSaveCancelled)
			*outSaveCancelled = false;

		std::string loadPath;
		std::string savePath;
		bool saveCancelled = false;
#ifdef __EMSCRIPTEN__
		if (m_webSaveRequested)
		{
			m_webSaveRequested = false;
			saveGraphToWeb(graph);
			if (outDidSave)
				*outDidSave = true;
		}
		if (m_webLoadRequested)
		{
			m_webLoadRequested = false;
			requestWebFileLoad();
		}
		int webFilePicked = EM_ASM_INT({
			if (Module.__sdfGraphPicked)
			{
				Module.__sdfGraphPicked = false;
				return 1;
			}
			return 0;
		});
		if (webFilePicked)
		{
			loadPath = WEB_UPLOAD_PATH;
		}
#endif
		for (auto& res : m_fileDialogs.drain())
		{
			if (res.tag == FileDialogTag::OpenShape)
			{
				if (res.error)
				{
					Logger::error("Open file dialog failed: " + res.errorMessage);
				}
				else if (!res.cancelled && !res.path.empty())
				{
					loadPath = std::move(res.path);
				}
			}
			else if (res.tag == FileDialogTag::SaveShape)
			{
				if (res.error)
				{
					Logger::error("Save file dialog failed: " + res.errorMessage);
					saveCancelled = true;
				}
				else if (res.cancelled || res.path.empty())
				{
					saveCancelled = true;
				}
				else
				{
					savePath = std::move(res.path);
					saveCancelled = false;
				}
			}
		}
		if (!loadPath.empty())
		{
			if (loadGraphFromFile(graph, loadPath))
			{
				outDirty = true;
				outSyncPositions = true;
				if (outDidLoad)
					*outDidLoad = true;
			}
		}
		if (!savePath.empty())
		{
			if (saveGraphToFile(graph, savePath))
			{
				if (outDidSave)
					*outDidSave = true;
			}
			else if (outSaveCancelled)
			{
				*outSaveCancelled = true;
			}
		}
		else if (saveCancelled && outSaveCancelled)
		{
			*outSaveCancelled = true;
		}
	}

	const std::deque<std::string>& EditorFileManager::getRecentFiles() const
	{
		return m_recentFiles;
	}

	void EditorFileManager::setSuppressRecentForCurrentFile(bool suppress)
	{
		m_suppressRecentForCurrentFile = suppress;
	}

	bool EditorFileManager::shouldSuppressRecentForCurrentFile() const
	{
		return m_suppressRecentForCurrentFile;
	}

	void EditorFileManager::addRecentFile(const std::string& path)
	{
		auto it = std::find(m_recentFiles.begin(), m_recentFiles.end(), path);
		if (it != m_recentFiles.end())
		{
			m_recentFiles.erase(it);
		}
		m_recentFiles.push_front(path);
		while (m_recentFiles.size() > 10)
		{
			m_recentFiles.pop_back();
		}
		saveRecentFiles();
#ifndef WEIRD_TOOLS_SHAPE_EDITOR_ONLY
		ToolsSession::getInstance().addRecentShape(path);
#endif
	}

	void EditorFileManager::clearRecentFiles()
	{
		m_recentFiles.clear();
		saveRecentFiles();
	}

	void EditorFileManager::loadRecentFiles()
	{
		m_recentFiles.clear();
		std::ifstream f("sdf_editor_recent.json");
		if (f.is_open())
		{
			try
			{
				json j;
				f >> j;
				if (j.is_array())
				{
					for (const auto& item : j)
					{
						if (item.is_string())
						{
							m_recentFiles.push_back(item.get<std::string>());
						}
					}
				}
			}
			catch (...)
			{
			}
		}
	}

	void EditorFileManager::saveRecentFiles()
	{
		std::ofstream f("sdf_editor_recent.json");
		if (f.is_open())
		{
			json j = json::array();
			for (const auto& p : m_recentFiles)
			{
				j.push_back(p);
			}
			f << j.dump(2);
		}
	}
} // namespace WeirdEngine::Tools::ShapeEd
