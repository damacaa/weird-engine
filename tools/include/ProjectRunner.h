#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct SDL_Process;

namespace WeirdEngine::Tools
{
	class ProjectRunner
	{
	public:
		enum class State
		{
			Idle,
			Configuring,
			Building,
			Running
		};

		ProjectRunner() = default;
		~ProjectRunner();

		ProjectRunner(const ProjectRunner&) = delete;
		ProjectRunner& operator=(const ProjectRunner&) = delete;

		/// Begins configuring (if needed), building in RelWithDebInfo, and running the project at `projectRoot`.
		/// Optional `extraArgs` are split like shell arguments and passed to the launched executable.
		/// Returns false and sets the last error if launch preconditions fail immediately.
		bool runProject(const std::string& projectRoot, const std::string& extraArgs = {});

		/// Stops any running configure/build process or launched game process.
		void stop();

		/// Polls active subprocess state; must be called once per frame.
		void update();

		State getState() const
		{
			return m_state;
		}

		bool isBusy() const
		{
			return m_state != State::Idle;
		}

		bool hasPendingError() const
		{
			return m_hasPendingError;
		}

		const std::string& getLastErrorTitle() const
		{
			return m_lastErrorTitle;
		}

		const std::string& getLastErrorMessage() const
		{
			return m_lastErrorMessage;
		}

		const std::string& getLastErrorDetails() const
		{
			return m_lastErrorDetails;
		}

		void clearPendingError()
		{
			m_hasPendingError = false;
		}

	private:
		bool startConfigure();
		bool startBuild();
		bool launchExecutable();

		void drainProcessOutput();
		void destroyProcess();
		void fail(const std::string& title, const std::string& message, const std::string& details = {});

		State m_state = State::Idle;
		SDL_Process* m_process = nullptr;

		std::filesystem::path m_cmakeExecutable;
		std::filesystem::path m_projectRoot;
		std::filesystem::path m_sourceDir;
		std::filesystem::path m_buildDir;
		std::filesystem::path m_buildSubDir;
		std::string m_targetName;
		bool m_isMultiConfig = false;
		std::vector<std::string> m_extraArgs;

		std::string m_outputTail;
		bool m_hasPendingError = false;
		std::string m_lastErrorTitle;
		std::string m_lastErrorMessage;
		std::string m_lastErrorDetails;
	};
} // namespace WeirdEngine::Tools
