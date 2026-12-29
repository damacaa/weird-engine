#pragma once

#include "shared/AsyncFileDialog.h"
#include <string>
#include <weird-engine.h>

namespace WeirdEngine::Tools
{
	class MainMenuScene : public Scene2D
	{
	public:
		MainMenuScene() = default;
		~MainMenuScene() override = default;

	protected:
		void onStart(Registry& registry, ServiceProvider& services) override;
		void onUpdate(Registry& registry, ServiceProvider& services) override;
		void onDestroy(Registry& registry, ServiceProvider& services) override;
		void onCustomUI(Registry& registry, ServiceProvider& services) override;

	private:
		enum class PendingDialogKind
		{
			None,
			ProjectFolder,
			NewProjectParentFolder,
			ClusterFile,
			ShapeFile
		};

		void openProjectDialog();
		void browseNewProjectParentDialog();
		void openClusterFileDialog();
		void openShapeFileDialog();
		void pollPendingDialogs(ServiceProvider& services);

		void tryOpenProjectFolder(ServiceProvider& services, const std::string& path);
		void openNewProjectModal();
		void renderNewProjectModal(ServiceProvider& services);
		void renderInitProjectModal(ServiceProvider& services);
		void renderToolsColumn(ServiceProvider& services, float colWidth);
		void renderRecentColumn(ServiceProvider& services, float colWidth);

		Shared::AsyncFileDialogQueue<PendingDialogKind> m_dialogs;

		bool m_openInitProjectModal = false;
		std::string m_pendingNewProjectFolder;

		bool m_openNewProjectModal = false;
		char m_newProjectNameBuf[128] = "NewProject";
		char m_newProjectParentBuf[512] = "";
		std::string m_newProjectError;

		int m_recentFilter = 0; // 0 = All, 1 = Projects, 2 = Clusters, 3 = Shapes
		char m_recentSearchBuf[128] = "";
	};
} // namespace WeirdEngine::Tools
