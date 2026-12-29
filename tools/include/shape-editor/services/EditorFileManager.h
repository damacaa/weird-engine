#pragma once

#include <deque>
#include <string>

#include "shape-editor/model/NodeGraph.h"
#include "shared/AsyncFileDialog.h"

namespace WeirdEngine::Tools::ShapeEd
{
	class EditorFileManager
	{
	public:
		EditorFileManager();
		~EditorFileManager() = default;

		void openSaveFileDialog();
		void openLoadFileDialog();

		bool saveGraph(const NodeGraph& graph);
		bool saveGraphToFile(const NodeGraph& graph, const std::string& path);
		bool loadGraphFromFile(NodeGraph& graph, const std::string& path, bool addToRecent = true);

		const std::string& getCurrentFilePath() const;
		void setCurrentFilePath(const std::string& path);
		bool hasCurrentFilePath() const;

		void setSuppressRecentForCurrentFile(bool suppress);
		bool shouldSuppressRecentForCurrentFile() const;

		void pollFileActions(NodeGraph& graph, bool& outDirty, bool& outSyncPositions, bool* outDidLoad = nullptr,
							 bool* outDidSave = nullptr, bool* outSaveCancelled = nullptr);

		const std::deque<std::string>& getRecentFiles() const;
		void addRecentFile(const std::string& path);
		void clearRecentFiles();
		void loadRecentFiles();
		void saveRecentFiles();

	private:
		enum class FileDialogTag
		{
			OpenShape,
			SaveShape
		};

#ifdef __EMSCRIPTEN__
		void requestWebFileLoad();
		void saveGraphToWeb(const NodeGraph& graph);
#endif

		Shared::AsyncFileDialogQueue<FileDialogTag> m_fileDialogs;
		std::deque<std::string> m_recentFiles;
		std::string m_currentFilePath;
		bool m_suppressRecentForCurrentFile = false;
#ifdef __EMSCRIPTEN__
		bool m_webLoadRequested = false;
		bool m_webSaveRequested = false;
#endif
	};
} // namespace WeirdEngine::Tools::ShapeEd
