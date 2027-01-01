#include "ProjectRunner.h"

#include "weird-engine/Logger.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string_view>
#include <vector>

namespace WeirdEngine::Tools
{
	namespace
	{
		constexpr size_t MAX_OUTPUT_TAIL_BYTES = 4096;
		constexpr size_t MAX_ERROR_DETAIL_LINES = 18;
		constexpr const char* BUILD_CONFIG = "RelWithDebInfo";

		std::string toLowerCopy(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(),
						   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		std::string trimCopy(std::string_view sv)
		{
			size_t start = 0;
			while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])))
			{
				++start;
			}
			size_t end = sv.size();
			while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])))
			{
				--end;
			}
			return std::string(sv.substr(start, end - start));
		}

		std::vector<std::string> splitCommandLineArgs(const std::string& raw)
		{
			std::vector<std::string> result;
			std::string current;
			bool inToken = false;
			char quoteChar = '\0';

			for (size_t i = 0; i < raw.size(); ++i)
			{
				const char c = raw[i];
				if (quoteChar != '\0')
				{
					if (quoteChar == '"' && c == '\\' && i + 1 < raw.size() &&
						(raw[i + 1] == '"' || raw[i + 1] == '\\'))
					{
						current.push_back(raw[++i]);
					}
					else if (c == quoteChar)
					{
						quoteChar = '\0';
					}
					else
					{
						current.push_back(c);
					}
				}
				else if (c == '"' || c == '\'')
				{
					quoteChar = c;
					inToken = true;
				}
				else if (std::isspace(static_cast<unsigned char>(c)))
				{
					if (inToken)
					{
						result.push_back(std::move(current));
						current.clear();
						inToken = false;
					}
				}
				else
				{
					current.push_back(c);
					inToken = true;
				}
			}

			if (inToken)
			{
				result.push_back(std::move(current));
			}
			return result;
		}

		bool isExecutableFile(const std::filesystem::path& p)
		{
			std::error_code ec;
			auto st = std::filesystem::status(p, ec);
			if (ec || !std::filesystem::is_regular_file(st))
			{
				return false;
			}
#ifdef _WIN32
			return true;
#else
			using std::filesystem::perms;
			const perms execBits = perms::owner_exec | perms::group_exec | perms::others_exec;
			return (st.permissions() & execBits) != perms::none;
#endif
		}

		std::filesystem::path findExecutableInPath(const std::string& name)
		{
			const char* pathEnv = SDL_GetEnvironmentVariable(SDL_GetEnvironment(), "PATH");
			if (pathEnv == nullptr || *pathEnv == '\0')
			{
				pathEnv = std::getenv("PATH");
			}
			if (pathEnv == nullptr || *pathEnv == '\0')
			{
				return {};
			}

#ifdef _WIN32
			constexpr char kPathDelimiter = ';';
			const std::vector<std::string> candidates = {name + ".exe", name + ".cmd", name + ".bat", name};
#else
			constexpr char kPathDelimiter = ':';
			const std::vector<std::string> candidates = {name};
#endif

			std::string_view remaining(pathEnv);
			while (!remaining.empty())
			{
				const size_t sep = remaining.find(kPathDelimiter);
				std::string_view entry = (sep == std::string_view::npos) ? remaining : remaining.substr(0, sep);
				if (sep == std::string_view::npos)
				{
					remaining = {};
				}
				else
				{
					remaining.remove_prefix(sep + 1);
				}

				std::string dirStr = trimCopy(entry);
				if (dirStr.size() >= 2 && dirStr.front() == '"' && dirStr.back() == '"')
				{
					dirStr = dirStr.substr(1, dirStr.size() - 2);
				}
				if (dirStr.empty())
				{
					continue;
				}

				std::filesystem::path dirPath(dirStr);
				for (const auto& candidate : candidates)
				{
					std::filesystem::path fullPath = dirPath / candidate;
					if (isExecutableFile(fullPath))
					{
						return fullPath;
					}
				}
			}

			return {};
		}

		std::string readCMakeCacheValue(const std::filesystem::path& cachePath, const std::string& key)
		{
			std::ifstream file(cachePath);
			if (!file.is_open())
			{
				return {};
			}

			const std::string prefix = key + ":";
			std::string line;
			while (std::getline(file, line))
			{
				if (!line.empty() && line.back() == '\r')
				{
					line.pop_back();
				}
				if (line.empty() || line[0] == '#' || line[0] == '/')
				{
					continue;
				}
				if (line.compare(0, prefix.size(), prefix) == 0)
				{
					const size_t eqPos = line.find('=', prefix.size());
					if (eqPos != std::string::npos)
					{
						return trimCopy(std::string_view(line).substr(eqPos + 1));
					}
				}
			}
			return {};
		}

		bool endsWithIgnoreCase(const std::string& value, const std::string& suffix)
		{
			if (value.size() < suffix.size())
			{
				return false;
			}
			return toLowerCopy(value.substr(value.size() - suffix.size())) == toLowerCopy(suffix);
		}

		bool isBuildCacheValid(const std::filesystem::path& cachePath)
		{
			std::error_code ec;
			if (!std::filesystem::exists(cachePath, ec) || !std::filesystem::is_regular_file(cachePath, ec))
			{
				return false;
			}

			const std::string projName = readCMakeCacheValue(cachePath, "CMAKE_PROJECT_NAME");
			if (projName.empty())
			{
				return false;
			}

			const std::string cxxCompiler = readCMakeCacheValue(cachePath, "CMAKE_CXX_COMPILER");
			if (!cxxCompiler.empty() && endsWithIgnoreCase(cxxCompiler, "-NOTFOUND"))
			{
				return false;
			}

			const std::string makeProgram = readCMakeCacheValue(cachePath, "CMAKE_MAKE_PROGRAM");
			if (!makeProgram.empty() && endsWithIgnoreCase(makeProgram, "-NOTFOUND"))
			{
				return false;
			}

			return true;
		}

		std::string parseProjectNameFromCMakeLists(const std::filesystem::path& cmakeListsPath)
		{
			std::ifstream file(cmakeListsPath);
			if (!file.is_open())
			{
				return {};
			}

			std::string cleaned;
			std::string line;
			while (std::getline(file, line))
			{
				bool inQuotes = false;
				for (size_t i = 0; i < line.size(); ++i)
				{
					const char c = line[i];
					if (c == '"' && (i == 0 || line[i - 1] != '\\'))
					{
						inQuotes = !inQuotes;
					}
					else if (c == '#' && !inQuotes)
					{
						line.resize(i);
						break;
					}
				}
				cleaned += line;
				cleaned.push_back('\n');
			}

			const std::string lower = toLowerCopy(cleaned);
			size_t pos = 0;
			while ((pos = lower.find("project", pos)) != std::string::npos)
			{
				const bool validBefore =
					(pos == 0) || (!std::isalnum(static_cast<unsigned char>(lower[pos - 1])) && lower[pos - 1] != '_');
				size_t after = pos + 7;
				if (!validBefore)
				{
					pos = after;
					continue;
				}
				while (after < lower.size() && std::isspace(static_cast<unsigned char>(lower[after])))
				{
					++after;
				}
				if (after >= lower.size() || lower[after] != '(')
				{
					pos = after;
					continue;
				}

				++after; // skip '('
				while (after < cleaned.size() && std::isspace(static_cast<unsigned char>(cleaned[after])))
				{
					++after;
				}
				if (after >= cleaned.size())
				{
					break;
				}

				if (cleaned[after] == '"')
				{
					++after;
					const size_t endQuote = cleaned.find('"', after);
					if (endQuote != std::string::npos)
					{
						return cleaned.substr(after, endQuote - after);
					}
					break;
				}

				size_t endToken = after;
				while (endToken < cleaned.size() && !std::isspace(static_cast<unsigned char>(cleaned[endToken])) &&
					   cleaned[endToken] != ')' && cleaned[endToken] != '"')
				{
					++endToken;
				}
				if (endToken > after)
				{
					return cleaned.substr(after, endToken - after);
				}
				pos = endToken;
			}

			return {};
		}

		std::string extractTailLines(const std::string& raw, size_t maxLines)
		{
			std::vector<std::string> lines;
			std::istringstream iss(raw);
			std::string line;
			while (std::getline(iss, line))
			{
				if (!line.empty() && line.back() == '\r')
				{
					line.pop_back();
				}
				if (!trimCopy(line).empty())
				{
					lines.push_back(std::move(line));
				}
			}

			if (lines.empty())
			{
				return {};
			}

			const size_t start = (lines.size() > maxLines) ? (lines.size() - maxLines) : 0;
			std::string result;
			for (size_t i = start; i < lines.size(); ++i)
			{
				if (!result.empty())
				{
					result.push_back('\n');
				}
				result += lines[i];
			}
			return result;
		}

		bool looksLikeMissingToolchain(const std::string& output)
		{
			const std::string lower = toLowerCopy(output);
			return lower.find("cmake_cxx_compiler") != std::string::npos ||
				   lower.find("cmake_c_compiler") != std::string::npos ||
				   lower.find("cmake_make_program") != std::string::npos ||
				   lower.find("could not create named generator") != std::string::npos ||
				   lower.find("no compiler") != std::string::npos ||
				   lower.find("is not able to compile a simple test program") != std::string::npos;
		}

		bool looksLikeLockedOutput(const std::string& output)
		{
			const std::string lower = toLowerCopy(output);
			return lower.find("lnk1168") != std::string::npos ||
				   lower.find("cannot open output file") != std::string::npos ||
				   lower.find("text file busy") != std::string::npos;
		}

		struct ScopedCurrentPath
		{
			std::filesystem::path previous;
			bool changed = false;

			explicit ScopedCurrentPath(const std::filesystem::path& targetDir)
			{
				if (targetDir.empty())
				{
					return;
				}
				std::error_code ec;
				previous = std::filesystem::current_path(ec);
				if (ec)
				{
					return;
				}
				std::filesystem::current_path(targetDir, ec);
				changed = !ec;
			}

			~ScopedCurrentPath()
			{
				if (changed && !previous.empty())
				{
					std::error_code ec;
					std::filesystem::current_path(previous, ec);
				}
			}
		};

		SDL_Process* spawnSDLProcess(const std::vector<std::string>& args, bool captureOutput,
									 const std::filesystem::path& workingDir = {})
		{
			std::vector<const char*> cArgs;
			cArgs.reserve(args.size() + 1);
			for (const auto& arg : args)
			{
				cArgs.push_back(arg.c_str());
			}
			cArgs.push_back(nullptr);

			SDL_PropertiesID props = SDL_CreateProperties();
			if (props == 0)
			{
				return nullptr;
			}

			SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
								   const_cast<char**>(reinterpret_cast<const char* const*>(cArgs.data())));
			SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);

			if (captureOutput)
			{
				SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
				SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
			}
			else
			{
				SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
				SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
			}

			SDL_Process* proc = nullptr;
			{
				ScopedCurrentPath cwdGuard(workingDir);
				proc = SDL_CreateProcessWithProperties(props);
			}
			SDL_DestroyProperties(props);
			return proc;
		}

		std::filesystem::path findBuiltExecutable(const std::filesystem::path& buildDir,
												  const std::filesystem::path& buildSubDir,
												  const std::string& targetName, const std::string& buildConfig,
												  bool isMultiConfig)
		{
#ifdef _WIN32
			const std::string exeName = targetName + ".exe";
#else
			const std::string exeName = targetName;
#endif
			const std::filesystem::path baseDir = buildSubDir.empty() ? buildDir : (buildDir / buildSubDir);

			std::vector<std::filesystem::path> candidates;
			if (isMultiConfig && !buildConfig.empty())
			{
				candidates.push_back(baseDir / buildConfig / exeName);
				candidates.push_back(baseDir / "bin" / buildConfig / exeName);
#ifdef __APPLE__
				candidates.push_back(baseDir / buildConfig / (targetName + ".app") / "Contents" / "MacOS" / targetName);
#endif
			}

			candidates.push_back(baseDir / exeName);
			candidates.push_back(baseDir / "bin" / exeName);
#ifdef __APPLE__
			candidates.push_back(baseDir / (targetName + ".app") / "Contents" / "MacOS" / targetName);
#endif

			for (const auto& candidate : candidates)
			{
				if (isExecutableFile(candidate))
				{
					return candidate;
				}
			}

			// Bounded fallback scan for custom output directories
			std::error_code ec;
			if (!std::filesystem::exists(baseDir, ec))
			{
				return {};
			}

			auto it = std::filesystem::recursive_directory_iterator(
				baseDir, std::filesystem::directory_options::skip_permission_denied, ec);
			auto end = std::filesystem::recursive_directory_iterator();
			for (; !ec && it != end; it.increment(ec))
			{
				if (it.depth() > 3)
				{
					it.disable_recursion_pending();
					continue;
				}

				const std::filesystem::path p = it->path();
				if (it->is_directory(ec))
				{
					const std::string dirName = toLowerCopy(p.filename().string());
					if (dirName == "cmakefiles" || dirName == ".cmake" || dirName == "weird-engine" ||
						dirName == "third-party" || dirName == "tools")
					{
						it.disable_recursion_pending();
					}
					continue;
				}

				if (p.filename().string() == exeName && isExecutableFile(p))
				{
					return p;
				}
			}

			return {};
		}
	} // namespace

	ProjectRunner::~ProjectRunner()
	{
		if (m_process != nullptr)
		{
			if (m_state == State::Configuring || m_state == State::Building)
			{
				SDL_KillProcess(m_process, true);
				SDL_WaitProcess(m_process, true, nullptr);
			}
			destroyProcess();
		}
	}

	bool ProjectRunner::runProject(const std::string& projectRoot, const std::string& extraArgs)
	{
		if (isBusy())
		{
			return false;
		}

		clearPendingError();
		m_outputTail.clear();
		m_extraArgs = splitCommandLineArgs(extraArgs);

		if (projectRoot.empty())
		{
			fail("No Project Open", "Open a project folder before running.");
			return false;
		}

		std::error_code ec;
		m_projectRoot = std::filesystem::weakly_canonical(std::filesystem::path(projectRoot), ec);
		if (ec || m_projectRoot.empty())
		{
			m_projectRoot = std::filesystem::path(projectRoot);
		}

		if (!std::filesystem::exists(m_projectRoot, ec) || !std::filesystem::is_directory(m_projectRoot, ec))
		{
			fail("Project Not Found", "Project folder does not exist:\n" + m_projectRoot.generic_string());
			return false;
		}

		const std::filesystem::path cmakeLists = m_projectRoot / "CMakeLists.txt";
		if (!std::filesystem::exists(cmakeLists, ec) || !std::filesystem::is_regular_file(cmakeLists, ec))
		{
			fail("Not a CMake Project",
				 "No CMakeLists.txt was found in the active project folder:\n" + m_projectRoot.generic_string());
			return false;
		}

		m_cmakeExecutable = findExecutableInPath("cmake");
		if (m_cmakeExecutable.empty())
		{
			fail("CMake Not Found",
				 "Could not find 'cmake' in your system PATH.\nInstall CMake and make sure it is available in PATH.");
			return false;
		}

		// Determine build directory: prefer <projectRoot>/build, or parent engine build for examples/*
		m_sourceDir = m_projectRoot;
		m_buildDir = m_projectRoot / "build";
		m_buildSubDir.clear();
		m_isMultiConfig = false;

		const std::filesystem::path localCache = m_buildDir / "CMakeCache.txt";
		if (!isBuildCacheValid(localCache) && m_projectRoot.has_parent_path())
		{
			const std::filesystem::path parentDir = m_projectRoot.parent_path();
			if (toLowerCopy(parentDir.filename().string()) == "examples" && parentDir.has_parent_path())
			{
				const std::filesystem::path engineRoot = parentDir.parent_path();
				const std::filesystem::path engineBuild = engineRoot / "build";
				const std::filesystem::path engineCache = engineBuild / "CMakeCache.txt";
				if (isBuildCacheValid(engineCache) &&
					toLowerCopy(readCMakeCacheValue(engineCache, "WEIRD_ENGINE_BUILD_EXAMPLES")) == "on")
				{
					m_sourceDir = engineRoot;
					m_buildDir = engineBuild;
					m_buildSubDir = std::filesystem::relative(m_projectRoot, engineRoot, ec);
				}
			}
		}

		m_targetName = parseProjectNameFromCMakeLists(cmakeLists);
		if (m_targetName.empty() && m_buildSubDir.empty())
		{
			m_targetName = readCMakeCacheValue(m_buildDir / "CMakeCache.txt", "CMAKE_PROJECT_NAME");
		}
		if (m_targetName.empty())
		{
			fail("Project Target Not Found",
				 "Could not determine the CMake project(...) target name from:\n" + cmakeLists.generic_string());
			return false;
		}

		const std::filesystem::path cachePath = m_buildDir / "CMakeCache.txt";
		if (isBuildCacheValid(cachePath))
		{
			m_isMultiConfig = !readCMakeCacheValue(cachePath, "CMAKE_CONFIGURATION_TYPES").empty();
			if (m_isMultiConfig || readCMakeCacheValue(cachePath, "CMAKE_BUILD_TYPE") == BUILD_CONFIG)
			{
				return startBuild();
			}
		}

		return startConfigure();
	}

	void ProjectRunner::stop()
	{
		if (m_process != nullptr)
		{
			Logger::log("[ProjectRunner] Stopping active process...");
			SDL_KillProcess(m_process, true);
			SDL_WaitProcess(m_process, true, nullptr);
			destroyProcess();
		}
		m_state = State::Idle;
		m_outputTail.clear();
	}

	void ProjectRunner::update()
	{
		if (m_process == nullptr)
		{
			if (m_state != State::Idle)
			{
				m_state = State::Idle;
			}
			return;
		}

		if (m_state == State::Configuring || m_state == State::Building)
		{
			drainProcessOutput();
		}

		int exitCode = 0;
		if (!SDL_WaitProcess(m_process, false, &exitCode))
		{
			return;
		}

		if (m_state == State::Configuring || m_state == State::Building)
		{
			drainProcessOutput();
		}

		destroyProcess();

		if (m_state == State::Configuring)
		{
			if (exitCode != 0)
			{
				const std::string details = extractTailLines(m_outputTail, MAX_ERROR_DETAIL_LINES);
				if (looksLikeMissingToolchain(m_outputTail))
				{
					fail("Compiler or Build Tool Not Found",
						 "CMake could not find a C++ compiler or build tool.\nMake sure your compiler toolchain is "
						 "installed and available in PATH.",
						 details);
				}
				else
				{
					fail("CMake Configure Failed",
						 "CMake configuration failed with exit code " + std::to_string(exitCode) + ".", details);
				}
				return;
			}

			const std::filesystem::path cachePath = m_buildDir / "CMakeCache.txt";
			m_isMultiConfig = !readCMakeCacheValue(cachePath, "CMAKE_CONFIGURATION_TYPES").empty();
			if (m_targetName.empty())
			{
				m_targetName = readCMakeCacheValue(cachePath, "CMAKE_PROJECT_NAME");
			}
			startBuild();
		}
		else if (m_state == State::Building)
		{
			if (exitCode != 0)
			{
				const std::string details = extractTailLines(m_outputTail, MAX_ERROR_DETAIL_LINES);
				if (looksLikeLockedOutput(m_outputTail))
				{
					fail("Build Failed",
						 "Build failed because the game executable is locked or already running (exit code " +
							 std::to_string(exitCode) + ").",
						 details);
				}
				else if (looksLikeMissingToolchain(m_outputTail))
				{
					fail("Compiler or Build Tool Not Found",
						 "Build failed because a compiler or build tool could not be found in PATH (exit code " +
							 std::to_string(exitCode) + ").",
						 details);
				}
				else
				{
					fail("Build Failed", "Project build failed with exit code " + std::to_string(exitCode) + ".",
						 details);
				}
				return;
			}

			launchExecutable();
		}
		else if (m_state == State::Running)
		{
			Logger::log("[ProjectRunner] Project exited with code " + std::to_string(exitCode) + ".");
			m_state = State::Idle;
		}
	}

	bool ProjectRunner::startConfigure()
	{
		m_outputTail.clear();
		std::vector<std::string> args = {
			m_cmakeExecutable.string(), "-S",
			m_sourceDir.string(),		"-B",
			m_buildDir.string(),		std::string("-DCMAKE_BUILD_TYPE=") + BUILD_CONFIG,
		};

		Logger::log("[ProjectRunner] Configuring project (" + std::string(BUILD_CONFIG) +
					"): " + m_sourceDir.generic_string());
		m_process = spawnSDLProcess(args, true);
		if (m_process == nullptr)
		{
			const char* err = SDL_GetError();
			fail("Failed to Launch CMake",
				 std::string("Could not start CMake process: ") + (err != nullptr ? err : "unknown error"));
			return false;
		}

		m_state = State::Configuring;
		return true;
	}

	bool ProjectRunner::startBuild()
	{
		m_outputTail.clear();
		std::vector<std::string> args = {
			m_cmakeExecutable.string(), "--build", m_buildDir.string(), "--target", m_targetName,
		};

		if (m_isMultiConfig)
		{
			args.push_back("--config");
			args.push_back(BUILD_CONFIG);
		}
		args.push_back("--parallel");

		Logger::log("[ProjectRunner] Building target '" + m_targetName + "' (" + std::string(BUILD_CONFIG) + ")...");
		m_process = spawnSDLProcess(args, true);
		if (m_process == nullptr)
		{
			const char* err = SDL_GetError();
			fail("Failed to Start Build",
				 std::string("Could not start CMake build process: ") + (err != nullptr ? err : "unknown error"));
			return false;
		}

		m_state = State::Building;
		return true;
	}

	bool ProjectRunner::launchExecutable()
	{
		const std::filesystem::path exePath =
			findBuiltExecutable(m_buildDir, m_buildSubDir, m_targetName, BUILD_CONFIG, m_isMultiConfig);
		if (exePath.empty())
		{
			fail("Executable Not Found", "Build succeeded, but the executable for target '" + m_targetName +
											 "' was not found in:\n" + m_buildDir.generic_string());
			return false;
		}

		std::vector<std::string> args = {exePath.string()};
		args.insert(args.end(), m_extraArgs.begin(), m_extraArgs.end());

		std::string launchLog = "[ProjectRunner] Launching: " + exePath.generic_string();
		for (const auto& extra : m_extraArgs)
		{
			launchLog += " " + extra;
		}
		Logger::log(launchLog);

		m_process = spawnSDLProcess(args, false, exePath.parent_path());
		if (m_process == nullptr)
		{
			const char* err = SDL_GetError();
			fail("Failed to Launch Project",
				 "Could not launch '" + exePath.generic_string() + "':\n" + (err != nullptr ? err : "unknown error"));
			return false;
		}

		m_state = State::Running;
		return true;
	}

	void ProjectRunner::drainProcessOutput()
	{
		if (m_process == nullptr)
		{
			return;
		}

		SDL_IOStream* stream = SDL_GetProcessOutput(m_process);
		if (stream == nullptr)
		{
			return;
		}

		char buf[2048];
		while (true)
		{
			const size_t bytesRead = SDL_ReadIO(stream, buf, sizeof(buf));
			if (bytesRead == 0)
			{
				break;
			}

			m_outputTail.append(buf, bytesRead);
			if (m_outputTail.size() > MAX_OUTPUT_TAIL_BYTES)
			{
				m_outputTail.erase(0, m_outputTail.size() - MAX_OUTPUT_TAIL_BYTES);
			}
		}
	}

	void ProjectRunner::destroyProcess()
	{
		if (m_process != nullptr)
		{
			SDL_DestroyProcess(m_process);
			m_process = nullptr;
		}
	}

	void ProjectRunner::fail(const std::string& title, const std::string& message, const std::string& details)
	{
		destroyProcess();
		m_state = State::Idle;
		m_lastErrorTitle = title;
		m_lastErrorMessage = message;
		m_lastErrorDetails = details;
		m_hasPendingError = true;

		Logger::error("[ProjectRunner] " + title + ": " + message);
		if (!details.empty())
		{
			Logger::error("[ProjectRunner] Output:\n" + details);
		}
	}
} // namespace WeirdEngine::Tools
