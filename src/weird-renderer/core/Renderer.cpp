#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dwmapi.h>
#include <windows.h>
#endif

#include "weird-renderer/core/Renderer.h"
#include "weird-renderer/core/WeirdFBDevEGL.h"

#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <sys/stat.h>

#ifndef WEIRD_DISABLE_IMGUI
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_hints.h>

#include "weird-audio/AudioEngine.h"
#include "weird-engine/Logger.h"
#include "weird-engine/Profiler.h"
#include "weird-renderer/core/MeshRenderPipeline.h"

#ifndef SHADERS_PATH
#define SHADERS_PATH
#endif // !SHADERS_PATH

namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		Renderer::Renderer(const DisplaySettings& settings, SDL_Window*& window)
			: m_window(window)
			, m_distanceSampleScale(settings.distanceSampleScale)
			, m_renderScale(settings.internalResolutionScale)
			, m_vSyncEnabled(settings.vSyncEnabled)
			, m_enableWindowDecorations(settings.enableWindowDecorations)
			, m_transparentBackground(settings.transparentBackground)
			, m_disableRenderingWhenUnfocused(settings.disableRenderingWhenUnfocused)
			, m_targetRefreshRate(settings.refreshRate)
			, m_defaultWorldSmoothFactor(std::max(0.0f, settings.worldSmoothFactor))
			, m_worldPipeline(nullptr)
			, m_uiPipeline(nullptr)
			, m_3DWorldPipeline(nullptr)
			, m_meshPipeline(nullptr)
			, m_postProcessPipeline(nullptr)
			, m_uiCamera((vec3(0.0f, 0.0f, 0.0f)))
		{
			setWindowSize(settings.width, settings.height);

			// Initialize world 2D pipeline
			SDF2DRenderPipeline::Config worldConfig;
			worldConfig.renderWidth = m_renderWidth;
			worldConfig.renderHeight = m_renderHeight;
			worldConfig.distanceSampleScale = m_distanceSampleScale;
			worldConfig.distanceOverscan = settings.worldDistanceOverscan;
			worldConfig.renderScale = m_renderScale;
			worldConfig.isUI = false;
			worldConfig.transparentBackground = m_transparentBackground;
			worldConfig.enableShadows = settings.enable2DLigthing;
			worldConfig.enableTransparentShadows = settings.enableTransparentShadows;
			worldConfig.enableJfaNormals = settings.enable2DLigthing;
			worldConfig.enableSubsurfaceScattering = settings.enable2DLigthing;
			worldConfig.sssStrength = settings.sssStrength;
			worldConfig.sssRadius = settings.sssRadius;
			worldConfig.edgeNormalWidth = settings.edgeNormalWidth;
			worldConfig.glassDispersion = settings.glassDispersion;
			worldConfig.shadowTint = settings.shadowTint;
			worldConfig.enableRefraction = true;
			worldConfig.refractionIntensity = 1.0f;
			worldConfig.enableAntialiasing = (m_renderScale >= 1.0f);
			worldConfig.enableMotionBlur = settings.enableMotionBlur;
			worldConfig.materialBlendIterations = settings.enableMaterialBlending ? 1 : 0;
			worldConfig.materialBlendSpeed = 10.0f;
			worldConfig.motionBlurBlendSpeed = settings.motionBlurBlendSpeed;
			worldConfig.motionBlurMethod = settings.motionBlurMethod;
			worldConfig.debugDistanceField = false;
			worldConfig.debugMaterialColors = false;
			worldConfig.ambienOcclusionRadius = 4.0f;
			worldConfig.ambienOcclusionStrength = settings.worldAmbientOcclusionStrength;
			worldConfig.ballK = settings.worldSmoothFactor;
			m_worldPipeline = new SDF2DRenderPipeline(worldConfig, m_renderPlane);

			// Initialize UI 2D pipeline
			SDF2DRenderPipeline::Config uiConfig;
			uiConfig.renderWidth = m_renderWidth;
			uiConfig.renderHeight = m_renderHeight;
			uiConfig.distanceSampleScale = m_distanceSampleScale;
			uiConfig.distanceOverscan = 0.0f;
			uiConfig.renderScale = m_renderScale;
			uiConfig.isUI = true;
			uiConfig.transparentBackground = m_transparentBackground;
			uiConfig.enableShadows = false;
			uiConfig.enableTransparentShadows = false;
			uiConfig.enableJfaNormals = settings.enable2DLigthing;
			uiConfig.enableSubsurfaceScattering = true;
			uiConfig.sssStrength = 3.0f;
			uiConfig.sssRadius = 0.001f;
			uiConfig.edgeNormalWidth = 0.012f;
			uiConfig.glassDispersion = 0.25f;
			uiConfig.enableRefraction = true;
			uiConfig.refractionIntensity = 0.22f;
			uiConfig.enableAntialiasing = (m_renderScale >= 1.0f);
			uiConfig.enableMotionBlur = settings.enableMotionBlur;
			uiConfig.materialBlendIterations = settings.enableMaterialBlending ? 1 : 0;
			uiConfig.materialBlendSpeed = 5.0f;
			uiConfig.motionBlurBlendSpeed = 5.0f;
			uiConfig.motionBlurMethod = MotionBlurMethod::AsymmetricDelta;
			uiConfig.debugDistanceField = false;
			uiConfig.debugMaterialColors = false;
			uiConfig.ballK = settings.uiSmoothFactor;
			uiConfig.ambienOcclusionRadius = 7.0f;
			uiConfig.ambienOcclusionStrength = settings.uiAmbientOcclusionStrength;
			m_uiPipeline = new SDF2DRenderPipeline(uiConfig, m_renderPlane);

			// Initialize 3D SDF pipeline
			SDF3DRenderPipeline::Config sdf3DConfig;
			sdf3DConfig.renderWidth = m_renderWidth;
			sdf3DConfig.renderHeight = m_renderHeight;
			sdf3DConfig.contrast = settings.raymarching3DContrast;
			sdf3DConfig.enablePathTracer = settings.enable3DPathTracer;
			sdf3DConfig.transparentBackground = m_transparentBackground;
			m_3DWorldPipeline = new SDF3DRenderPipeline(sdf3DConfig, m_renderPlane);

			// Initialize mesh pipeline
			m_meshPipeline = new MeshRenderPipeline();
			m_meshPipeline->resize(m_renderWidth, m_renderHeight);

			// Initialize post-processing pipeline
			m_postProcessPipeline =
				new PostProcessPipeline(settings.postProcess, m_renderWidth, m_renderHeight, m_windowWidth,
										m_windowHeight, m_renderPlane, m_transparentBackground);

			// Enable culling
			glCullFace(GL_BACK);
			glFrontFace(GL_CCW);
		}

		Renderer::~Renderer()
		{
			freeAll();
			delete m_worldPipeline;
			delete m_uiPipeline;
			delete m_3DWorldPipeline;
			delete m_meshPipeline;
			delete m_postProcessPipeline;
		}

		void Renderer::render(Scene& scene, const double time, const double delta)
		{
			PROFILE_SCOPE("Scene render");

#ifdef WEIRD_TEST_HOOKS
			// Test hook: WEIRD_SCREENSHOT_FRAME=N saves a screenshot on frame N
			// (lets us verify rendering on headless devices).
			{
				static long screenshotFrame = -2;
				static unsigned long frameCount = 0;
				if (screenshotFrame == -2)
				{
					const char* env = SDL_getenv("WEIRD_SCREENSHOT_FRAME");
					screenshotFrame = env ? atol(env) : -1;
				}
				frameCount++;
				if (screenshotFrame > 0 && frameCount >= (unsigned long)screenshotFrame)
				{
					m_takeScreenshot = true;
					screenshotFrame = -1;
				}
			}
#endif

			double clampedDelta = std::clamp(delta, 0.0, 1.0 / m_targetRefreshRate);
			clampedDelta = scene.getTime() > 1.0 ? clampedDelta : scene.getTime() * clampedDelta;

			const bool sceneChanged = (scene.getSceneInstanceId() != m_lastSceneInstanceId);
			if (sceneChanged)
			{
				scene.mark2DShaderSyncNeeded();
			}
			if (scene.shouldResetCameraReprojection() || sceneChanged)
			{
				m_lastSceneInstanceId = scene.getSceneInstanceId();
				scene.clearResetCameraReprojection();
				resetCameraReprojection();
			}

			if (sceneChanged || scene.consumeWorldSmoothFactorDirty())
			{
				const float overrideK = scene.getWorldSmoothFactorOverride();
				if (m_worldPipeline)
				{
					m_worldPipeline->setBallK(overrideK >= 0.0f ? overrideK : m_defaultWorldSmoothFactor);
				}
			}

			const auto renderMode = scene.getRenderMode();
			const bool enable2D =
				renderMode == Scene::RenderMode::RayMarching2D || renderMode == Scene::RenderMode::RayMarchingBoth;
			const bool enable3D = renderMode != Scene::RenderMode::RayMarching2D;
			const bool wantBloom = m_postProcessPipeline && m_postProcessPipeline->isBloomActive();
			const bool worldDebugActive = m_worldPipeline && m_worldPipeline->isDebugViewActive();
			const bool worldUsesHdr = wantBloom && !(enable2D && worldDebugActive);

			if (m_3DWorldPipeline)
			{
				m_3DWorldPipeline->setHdrOutput(enable3D && worldUsesHdr);
			}
			if (m_worldPipeline)
			{
				m_worldPipeline->setHdrOutput(enable2D && worldUsesHdr);
				m_worldPipeline->setLinearBackground(enable2D && enable3D && worldUsesHdr);
			}

			auto& result = renderScene(scene, time, clampedDelta);
			output(scene, result, worldUsesHdr, clampedDelta);
			glFinish();

#ifndef WEIRD_DISABLE_IMGUI
			{
				PROFILE_SCOPE("ImGui");

				ImGui_ImplOpenGL3_NewFrame();
				ImGui_ImplSDL3_NewFrame();
				ImGui::NewFrame();

				scene.renderCustomUI();

				if (m_showDebugUI)
				{
					ImGui::Begin("Engine Settings");

					if (ImGui::BeginTabBar("EngineTabBar"))
					{
						scene.renderSettingsTab();
						scene.renderHierarchyTab();

						if (ImGui::BeginTabItem("Console"))
						{
							Logger::drawImGuiConsole();
							ImGui::EndTabItem();
						}

						if (ImGui::BeginTabItem("Renderer"))
						{
							m_worldPipeline->showDebugUI(&scene.getLighting2D());
							m_uiPipeline->showDebugUI();
							m_3DWorldPipeline->showDebugUI();
							m_meshPipeline->showDebugUI();
							m_postProcessPipeline->showDebugUI();

							if (ImGui::Button("Take Screenshot"))
							{
								m_takeScreenshot = true;
							}

							bool isFullscreen = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0;
							if (ImGui::Checkbox("Fullscreen", &isFullscreen))
							{
								SDL_SetWindowFullscreen(m_window, isFullscreen);
							}

							bool windowDecorations = m_enableWindowDecorations;
							if (ImGui::Checkbox("Window Decorations", &windowDecorations))
							{
								setWindowDecorations(windowDecorations);
							}

							bool alwaysOnTop = isAlwaysOnTop();
							if (ImGui::Checkbox("Always On Top", &alwaysOnTop))
							{
								setAlwaysOnTop(alwaysOnTop);
							}

							bool transparentBg = m_transparentBackground;
#ifndef _WIN32
							const bool canToggleTransparent =
								m_window && (SDL_GetWindowFlags(m_window) & SDL_WINDOW_TRANSPARENT) != 0;
							ImGui::BeginDisabled(!canToggleTransparent);
#endif
							if (ImGui::Checkbox("Transparent Background", &transparentBg))
								setTransparentBackground(transparentBg);
#ifndef _WIN32
							ImGui::EndDisabled();
							if (!canToggleTransparent && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
								ImGui::SetTooltip("Requires --transparent or transparentBackground = true at startup");
#endif

							if (ImGui::Checkbox("VSync", &m_vSyncEnabled))
							{
								updateVSyncSetting();
							}

							ImGui::Checkbox("Disable Rendering When Unfocused", &m_disableRenderingWhenUnfocused);

							bool isMuted = WeirdAudio::AudioEngine::getInstance().isMuted();
							if (ImGui::Checkbox("Mute Audio", &isMuted))
							{
								if (isMuted)
									WeirdAudio::AudioEngine::getInstance().mute();
								else
									WeirdAudio::AudioEngine::getInstance().unmute();
							}

							if (!m_lastScreenshotPath.empty())
							{
								ImGui::SameLine();
								ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.8f, 1.0f, 1.0f));
								ImGui::TextUnformatted(m_lastScreenshotPath.c_str());
								ImGui::PopStyleColor();
								if (ImGui::IsItemHovered())
								{
									ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
									ImGui::SetTooltip("Click to open");
								}
								if (ImGui::IsItemClicked())
								{
									std::string url = "file://" + m_lastScreenshotPath;
									SDL_OpenURL(url.c_str());
								}
							}
							ImGui::EndTabItem();
						}

						scene.renderPhysicsTab();
						scene.renderAudioTab();

						ImGui::EndTabBar();
					}

					ImGui::End();
				}

				if (m_showStatsUI)
				{
					drawStatsUI(scene, delta);
				}

				ImGui::Render();
				glBindFramebuffer(GL_FRAMEBUFFER, 0);
				glViewport(0, 0, m_windowWidth, m_windowHeight);
				ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
			}
#endif

			{
				PROFILE_SCOPE("Synchronization");
				if (IsFBDevEGLActive())
				{
					SwapFBDevBuffers();
				}
				else
				{
					SDL_GL_SwapWindow(m_window);
				}
			}
		}

		void Renderer::setWindowTitle(const char* name)
		{
			if (m_window)
			{
				SDL_SetWindowTitle(m_window, name);
			}
		}

		void Renderer::setWindowSize(unsigned int width, unsigned int height)
		{
			m_windowWidth = width;
			m_windowHeight = height;
			m_renderWidth = static_cast<unsigned int>(width * m_renderScale);
			m_renderHeight = static_cast<unsigned int>(height * m_renderScale);

			Display::width = m_windowWidth;
			Display::height = m_windowHeight;
			Display::rWidth = m_renderWidth;
			Display::rHeight = m_renderHeight;

			freeAll();

			m_combineResultTexture = Texture(m_renderWidth, m_renderHeight, Texture::TextureType::Data);
			m_combinationRender = RenderTarget(false);
			m_combinationRender.bindColorTextureToFrameBuffer(m_combineResultTexture);

			m_outputTexture = Texture(m_windowWidth, m_windowHeight, Texture::TextureType::Data);
			m_outputResolutionRender = RenderTarget(false);
			m_outputResolutionRender.bindColorTextureToFrameBuffer(m_outputTexture);

			m_renderPlane = RenderPlane();

			// Resize pipelines if they've been initialized
			if (m_worldPipeline)
			{
				m_worldPipeline->resize(m_renderWidth, m_renderHeight);
				m_uiPipeline->resize(m_renderWidth, m_renderHeight);
				m_3DWorldPipeline->resize(m_renderWidth, m_renderHeight);
				m_meshPipeline->resize(m_renderWidth, m_renderHeight);
				if (m_postProcessPipeline)
				{
					m_postProcessPipeline->resize(m_renderWidth, m_renderHeight, m_windowWidth, m_windowHeight);
				}
			}

			glm::vec3 position = glm::vec3(0.0f, 0.0f, (float)m_windowHeight);
			glm::vec3 orientation = glm::vec3(0.0f, 0.0f, -1.0f);
			glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
			auto cameraMatrix = glm::lookAt(position, position + orientation, up);

			m_uiCamera.view = cameraMatrix;
			m_uiCamera.position = position;

			updateVSyncSetting();
		}

		void Renderer::output(Scene& scene, Texture& texture, bool worldIsHdr, const double delta)
		{
			Texture* finalResultTexture = nullptr;
			bool uiOutputHdr = false;
			{
				PROFILE_SCOPE("UI Render");

				// Render UI
				// Shape data
				m_uiPipeline->getShapeShader().use();
				scene.updateUIShader(m_uiPipeline->getShapeShader());

				const vec4* uiDotData = nullptr;
				uint32_t uiDotCount = 0;
				const vec4* uiShapeData = nullptr;
				const Shape2DAABB* uiShapeBounds = nullptr;
				uint32_t uiShapeCount = 0;
				scene.getUIData(uiDotData, uiDotCount, uiShapeData, uiShapeBounds, uiShapeCount);

				uiOutputHdr = worldIsHdr && !m_uiPipeline->isDebugViewActive();
				m_uiPipeline->setLinearBackground(worldIsHdr);
				m_uiPipeline->setHdrOutput(uiOutputHdr);

				static const std::vector<Light2D> s_emptyLights2D;
				static const Lighting2DSettings s_uiLighting{};
				double time = scene.getTime();
				finalResultTexture = &m_uiPipeline->render(
					uiDotData, uiDotCount, uiShapeData, uiShapeBounds, uiShapeCount, s_emptyLights2D,
					scene.getMaterials2D(), m_uiCamera, time, delta, scene.getBackground(), s_uiLighting, &texture);
			}

			m_postProcessPipeline->renderOutput(*finalResultTexture, uiOutputHdr, scene.getTime(), m_renderScale);

			// Screenshot
			if (m_takeScreenshot)
			{
				m_takeScreenshot = false;
				std::time_t t = std::time(nullptr);
				char timeBuf[32];
				struct tm tmBuf;
#if defined(_WIN32)
				localtime_s(&tmBuf, &t);
#else
				localtime_r(&t, &tmBuf);
#endif
				std::strftime(timeBuf, sizeof(timeBuf), "%Y%m%d_%H%M%S", &tmBuf);
				std::string filename = std::string("screenshot_") + timeBuf + ".bmp";
				m_postProcessPipeline->renderOutputToTarget(m_outputResolutionRender);
				m_outputTexture.saveToDisk(filename.c_str());
				m_lastScreenshotPath = std::filesystem::absolute(filename).string();
			}
		}

		void Renderer::freeAll()
		{
			m_combinationRender.free();
			m_outputResolutionRender.free();

			m_combineResultTexture.dispose();
			m_outputTexture.dispose();
		}

		void Renderer::setWindowDecorations(bool enabled)
		{
			m_enableWindowDecorations = enabled;
			if (m_window)
			{
				SDL_SetWindowBordered(m_window, enabled);
				SDL_SetWindowResizable(m_window, enabled);
			}
		}

		void Renderer::setTransparentBackground(bool enabled)
		{
			if (!m_window)
				return;
#ifndef _WIN32
			if ((SDL_GetWindowFlags(m_window) & SDL_WINDOW_TRANSPARENT) == 0)
				return;
#endif
			m_transparentBackground = enabled;

			if (m_worldPipeline)
				m_worldPipeline->setTransparentBackground(enabled);
			if (m_uiPipeline)
				m_uiPipeline->setTransparentBackground(enabled);
			if (m_3DWorldPipeline)
				m_3DWorldPipeline->setTransparentBackground(enabled);
			if (m_postProcessPipeline)
				m_postProcessPipeline->setTransparentBackground(enabled);

#ifdef _WIN32
			if (auto* hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(m_window),
																	  SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)))
			{
				using DwmBlurFn = HRESULT(WINAPI*)(HWND, const DWM_BLURBEHIND*);
				static HMODULE s_dwm = LoadLibraryW(L"dwmapi.dll");
				static auto s_dwmBlur =
					s_dwm ? reinterpret_cast<DwmBlurFn>(GetProcAddress(s_dwm, "DwmEnableBlurBehindWindow")) : nullptr;
				if (s_dwmBlur)
				{
					HRGN rgn = enabled ? CreateRectRgn(-1, -1, 0, 0) : nullptr;
					DWM_BLURBEHIND bb{enabled ? static_cast<DWORD>(DWM_BB_ENABLE | DWM_BB_BLURREGION)
											  : static_cast<DWORD>(DWM_BB_ENABLE),
									  enabled ? TRUE : FALSE, rgn, FALSE};
					s_dwmBlur(hwnd, &bb);
					if (rgn)
						DeleteObject(rgn);
				}
			}
#endif
		}

		void Renderer::updateVSyncSetting()
		{
			if (m_vSyncEnabled)
			{
				// Try -1 (Adaptive) first
				int result = SDL_GL_SetSwapInterval(-1);

				// If Adaptive fails, fall back to Standard (1)
				if (result != 0)
				{
					result = SDL_GL_SetSwapInterval(1);
				}
			}
			else
			{
				SDL_GL_SetSwapInterval(0); // Disable VSync
			}
		}

		SDL_Window* Renderer::getWindow()
		{
			return m_window;
		}

		void Renderer::resetCameraReprojection()
		{
			if (m_worldPipeline)
			{
				m_worldPipeline->resetCameraReprojection();
			}
			if (m_uiPipeline)
			{
				m_uiPipeline->resetCameraReprojection();
			}
		}

		void Renderer::drawStatsUI(Scene& scene, double delta)
		{
#ifndef WEIRD_DISABLE_IMGUI
			float fps = delta > 0.0 ? (float)(1.0 / delta) : 0.0f;
			float frameTimeMs = (float)(delta * 1000.0);

			m_frametimeHistory[m_historyOffset] = frameTimeMs;
			m_historyOffset = (m_historyOffset + 1) % STATS_HISTORY_SIZE;

			ImGui::SetNextWindowSize(ImVec2(500, 640), ImGuiCond_FirstUseEver);
			ImGui::Begin("Performance Stats");

			// FPS / Frametime header
			ImGui::Text("FPS: %.1f  |  Frame: %.2f ms", fps, frameTimeMs);

			char ftOverlay[32];
			snprintf(ftOverlay, sizeof(ftOverlay), "%.2f ms", frameTimeMs);
			ImGui::PlotLines("##ft", m_frametimeHistory, STATS_HISTORY_SIZE, m_historyOffset, ftOverlay, 0.0f, 100.0f,
							 ImVec2(ImGui::GetContentRegionAvail().x, 50));

			ImGui::Spacing();

			ImGui::TextDisabled("Profiler Scopes  (last frame)");
			ImGui::Spacing();

			auto& profiler = Profiler::get();
			const auto& stats = profiler.getLastFrameStats();

			if (stats.empty())
			{
				ImGui::TextDisabled("Warming up...");
				ImGui::End();
				return;
			}

			// Top-level scope time as the 100% baseline
			double topMs = 0.0;
			for (const auto& s : stats)
			{
				if (s.depth == 0 && s.count > 0)
				{
					topMs = s.totalTimeMs / s.count;
					break;
				}
			}

			if (topMs <= 0.0)
				topMs = 1.0;

			static const ImVec4 depthColors[] = {
				{0.30f, 0.70f, 1.00f, 1.0f}, // depth 0 — blue
				{0.35f, 0.90f, 0.50f, 1.0f}, // depth 1 — green
				{1.00f, 0.70f, 0.25f, 1.0f}, // depth 2 — orange
				{0.85f, 0.40f, 0.90f, 1.0f}, // depth 3 — purple
				{0.85f, 0.35f, 0.35f, 1.0f}, // depth 4 — red
			};
			constexpr int MAX_DEPTH_COLORS = 5;
			const float NAME_COLUMN_W = 180.0f;
			const float INDENT_PX = 16.0f;
			const float ROW_H = ImGui::GetTextLineHeight() + 2.0f;

			if (ImGui::BeginTabBar("ProfilerTabs"))
			{
				if (ImGui::BeginTabItem("List View"))
				{
					for (size_t i = 0; i < stats.size(); ++i)
					{
						const auto& stat = stats[i];
						if (stat.count == 0 || stat.depth == 0)
							continue;

						double avgMs = stat.totalTimeMs / stat.count;

						float fraction = (float)(avgMs / topMs);
						fraction = std::min(1.0f, std::max(0.0f, fraction));
						float indentOff = (stat.depth - 1) * INDENT_PX;
						float availW = ImGui::GetContentRegionAvail().x;

						// Scope name (indented)
						ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indentOff);
						ImGui::TextUnformatted(stat.name);

						// Progress bar on the same line
						ImGui::SameLine(NAME_COLUMN_W + indentOff + 10.0f);
						char barLabel[64];
						snprintf(barLabel, sizeof(barLabel), "%.3f ms  %.3f%%", avgMs, fraction * 100.0f);
						float barW = availW - NAME_COLUMN_W - indentOff - 10.0f;
						if (barW > 10.0f)
						{
							int ci = std::min(stat.depth - 1, MAX_DEPTH_COLORS - 1);
							ImGui::PushStyleColor(ImGuiCol_PlotHistogram, depthColors[ci]);
							ImGui::ProgressBar(fraction, ImVec2(barW, ROW_H), barLabel);
							ImGui::PopStyleColor();
						}
					}
					ImGui::EndTabItem();
				}

				if (ImGui::BeginTabItem("Timeline View"))
				{
					ImDrawList* drawList = ImGui::GetWindowDrawList();
					ImVec2 p0 = ImGui::GetCursorScreenPos();
					float availW = ImGui::GetContentRegionAvail().x;
					float rowH = ImGui::GetTextLineHeight() + 4.0f;

					int maxDepth = 0;
					for (const auto& s : stats)
					{
						if (s.depth > 0)
							maxDepth = std::max(maxDepth, s.depth - 1);
					}

					float totalH = (maxDepth + 1) * rowH;
					ImGui::InvisibleButton("##timeline", ImVec2(availW, totalH));

					float currentX[32] = {0};

					for (size_t i = 0; i < stats.size(); ++i)
					{
						const auto& stat = stats[i];
						if (stat.count == 0 || stat.depth == 0 || stat.depth >= 33)
							continue;

						int renderDepth = stat.depth - 1;
						double avgMs = stat.totalTimeMs / stat.count;
						float fraction = (float)(avgMs / topMs);
						fraction = std::min(1.0f, std::max(0.0f, fraction));
						float w = std::max(1.0f, fraction * availW);

						float x = currentX[renderDepth];
						float y = renderDepth * rowH;

						ImVec2 rectMin = ImVec2(p0.x + x, p0.y + y);
						ImVec2 rectMax = ImVec2(p0.x + x + w, p0.y + y + rowH - 1.0f);

						int ci = std::min(renderDepth, MAX_DEPTH_COLORS - 1);
						ImU32 col = ImGui::ColorConvertFloat4ToU32(depthColors[ci]);

						bool hovered = ImGui::IsMouseHoveringRect(rectMin, rectMax);
						if (hovered)
						{
							ImVec4 hc = depthColors[ci];
							hc.x = std::min(1.0f, hc.x * 1.2f);
							hc.y = std::min(1.0f, hc.y * 1.2f);
							hc.z = std::min(1.0f, hc.z * 1.2f);
							col = ImGui::ColorConvertFloat4ToU32(hc);
						}

						drawList->AddRectFilled(rectMin, rectMax, col);
						drawList->AddRect(rectMin, rectMax, IM_COL32(0, 0, 0, 100));

						if (w > 20.0f)
						{
							ImGui::PushClipRect(rectMin, rectMax, true);
							drawList->AddText(ImVec2(rectMin.x + 2, rectMin.y + 1), IM_COL32(255, 255, 255, 255),
											  stat.name);
							ImGui::PopClipRect();
						}

						if (hovered)
						{
							ImGui::BeginTooltip();
							ImGui::Text("%s", stat.name);
							ImGui::Text("%.3f ms (%.1f%%)", avgMs, fraction * 100.0f);
							ImGui::EndTooltip();
						}

						currentX[renderDepth] += w;
						if (renderDepth + 1 < 32)
							currentX[renderDepth + 1] = x;
					}
					ImGui::EndTabItem();
				}
				if (ImGui::BeginTabItem("Physics Stats"))
				{
					ImGui::Spacing();
					scene.renderPhysicsStatsUI();
					ImGui::EndTabItem();
				}
				ImGui::EndTabBar();
			}

			ImGui::Spacing();
			ImGui::Separator();

			if (profiler.isRealtime())
			{
				bool historyEnabled = profiler.isHistoryEnabled();
				if (ImGui::Checkbox("Enable History Buffer", &historyEnabled))
				{
					profiler.setHistoryEnabled(historyEnabled);
				}

				if (historyEnabled)
				{
					ImGui::SameLine();
					ImGui::TextDisabled("(%d/%d frames captured)", profiler.getHistoryCapturedCount(),
										profiler.getHistoryCapacity());
				}

				if (profiler.isPaused())
				{
					if (ImGui::Button("Resume Profiler"))
					{
						profiler.resume();
					}

					if (historyEnabled && profiler.getHistoryCapturedCount() > 0)
					{
						int maxIdx = profiler.getHistoryCapturedCount() - 1;
						if (maxIdx < 0)
							maxIdx = 0;
						int pIndex = profiler.getPlaybackIndex();
						if (ImGui::SliderInt("Scrub History", &pIndex, 0, maxIdx))
						{
							profiler.setPlaybackIndex(pIndex);
						}
					}
				}
				else
				{
					if (ImGui::Button("Pause & Inspect Frame"))
					{
						profiler.pause();
					}
				}

				if (ImGui::Button("Start Average Report"))
				{
					profiler.startRecording();
				}
			}
			else if (profiler.isRecordingReport())
			{
				ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.0f, 1.0f), "Recording average report... (%.1fs / 10.0s)",
								   profiler.getReportProgressSeconds());
				if (ImGui::Button("Cancel & Return to Realtime"))
				{
					profiler.enableRealtime();
				}
			}
			else if (profiler.isReportFinished())
			{
				ImGui::TextColored(ImVec4(0.0f, 1.0f, 0.0f, 1.0f), "Average Report Completed");
				if (ImGui::Button("Restart Average Report"))
				{
					profiler.startRecording();
				}
				ImGui::SameLine();
				if (ImGui::Button("Return to Realtime"))
				{
					profiler.enableRealtime();
				}
				if (ImGui::Button("Copy Report to Clipboard"))
				{
					ImGui::SetClipboardText(profiler.getReportString().c_str());
				}
			}

			ImGui::End();
#endif
		}

		Texture& Renderer::renderScene(Scene& scene, const double time, const double delta)
		{
			PROFILE_SCOPE("World Render");

			// Determine render mode
			auto renderMode = scene.getRenderMode();
			bool enable2D =
				renderMode == Scene::RenderMode::RayMarching2D || renderMode == Scene::RenderMode::RayMarchingBoth;
			bool enable3D = renderMode != Scene::RenderMode::RayMarching2D;

			// Get camera
			auto& sceneCamera = scene.getCamera();

			if (renderMode == Scene::RenderMode::RayMarchingBoth)
			{
				sceneCamera.fov = 90.0f;
			}

			// Updates and exports the camera matrix to the Vertex Shader
			sceneCamera.updateMatrix(m_windowWidth, m_windowHeight);

			// 3D
			if (enable3D)
			{
				PROFILE_SCOPE("3D Render", enable2D);

				auto& lights3D = scene.getLights3D();

				// --- 1. GBuffer pass: render mesh geometry first ---
				// Depth testing and culling must be enabled for correct GBuffer writes.
				{
					PROFILE_SCOPE("Mesh GBuffer");
					glEnable(GL_CULL_FACE);
					glEnable(GL_DEPTH_TEST);
					glDepthFunc(GL_LEQUAL);
					glDepthMask(GL_TRUE);
					glDisable(GL_BLEND);
					glFrontFace(GL_CCW);

					// outputTarget (SDF render target) is forwarded to Scene::onRender callbacks
					m_meshPipeline->render(m_3DWorldPipeline->getRenderTarget(), scene.getDrawQueue(), sceneCamera,
										   lights3D);
					Profiler::get().gpuSync();
				}

				// --- 2. SDF ray-marching pass: composites with GBuffer ---
				// The SDF shader reads mesh albedo/position/normal from the GBuffer and applies
				// SDF-sourced lighting to mesh surfaces.  SDFs cast shadows/colour onto meshes.
				{
					PROFILE_SCOPE("3D SDF");
					glDisable(GL_CULL_FACE);
					glEnable(GL_DEPTH_TEST);
					glDepthFunc(GL_ALWAYS);
					glDepthMask(GL_TRUE);

					scene.update3DWorldShader(m_3DWorldPipeline->getShader());

					static uint32_t dataSize3D = 0;
					static uint32_t shapeCount3D = 0;
					static vec4* data3D = nullptr;
					scene.get3DShapesData(data3D, dataSize3D, shapeCount3D);

					SDF3DRenderPipeline::GBuffer gbuffer = {
						m_meshPipeline->getGBufferAlbedo(), m_meshPipeline->getGBufferWorldPos(),
						m_meshPipeline->getGBufferNormal(), m_meshPipeline->getGBufferMaterial(),
						m_meshPipeline->getDepthTexture(),	m_meshPipeline->getBackDepthTexture()};

					m_3DWorldPipeline->render(data3D, dataSize3D, shapeCount3D, lights3D, sceneCamera, scene.getTime(),
											  gbuffer, scene.getMaterials3D(), scene.getBackground().primaryColor.a);
					glEnable(GL_CULL_FACE);
					glEnable(GL_DEPTH_TEST);
					glDepthFunc(GL_LEQUAL);
					scene.renderExtra(m_3DWorldPipeline->getRenderTarget());
					glDisable(GL_CULL_FACE);
					glDisable(GL_DEPTH_TEST);
					Profiler::get().gpuSync();
				}

				if (!enable2D)
				{
					return m_3DWorldPipeline->getOutputTexture();
				}
			}

			// TODO: abstract this
			glDisable(GL_DEPTH_TEST);

			// 2D
			if (enable2D)
			{
				PROFILE_SCOPE("2D Render", enable3D);

				m_worldPipeline->getShapeShader().use();
				scene.update2DWorldShader(m_worldPipeline->getShapeShader());

				const vec4* dotData = nullptr;
				uint32_t dotCount = 0;
				const vec4* shapeData = nullptr;
				const Shape2DAABB* shapeBounds = nullptr;
				uint32_t shapeCount = 0;
				scene.get2DShapesData(dotData, dotCount, shapeData, shapeBounds, shapeCount);

				auto& lights2D = scene.getLights2D();
				auto& texture = m_worldPipeline->render(dotData, dotCount, shapeData, shapeBounds, shapeCount, lights2D,
														scene.getMaterials2D(), sceneCamera, scene.getTime(), delta,
														scene.getBackground(), scene.getLighting2D(),
														enable3D ? &m_3DWorldPipeline->getOutputTexture() : nullptr);
				// In both pure 2D and RayMarchingBoth modes, the 2D pipeline's output is the final result.
				// When enable3D is true, the 3D texture was already passed as the background so it's baked in.
				return texture;
			}

			// Pure 3D: should have been returned earlier; fall back to 3D output.
			return m_3DWorldPipeline->getOutputTexture();
		}

	} // namespace WeirdRenderer
} // namespace WeirdEngine
namespace WeirdEngine
{
	namespace WeirdRenderer
	{
		void Renderer::handleEvent(const SDL_Event& event)
		{
			if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
			{
				switch (event.key.key)
				{
					case SDLK_F3:
						m_showDebugUI = !m_showDebugUI;
						break;
					case SDLK_F4:
						m_showStatsUI = !m_showStatsUI;
						if (m_showStatsUI)
							Profiler::get().enableRealtime();
						else
							Profiler::get().disableRealtime();
						break;
					case SDLK_F11:
					{
						bool isFullscreen = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0;
						SDL_SetWindowFullscreen(m_window, !isFullscreen);
						break;
					}
				}
			}
		}
	} // namespace WeirdRenderer
} // namespace WeirdEngine