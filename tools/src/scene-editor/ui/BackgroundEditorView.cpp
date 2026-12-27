#include "scene-editor/ui/BackgroundEditorView.h"

#include "weird-engine.h"

#include <algorithm>
#include <cstdio>
#include <imgui.h>

namespace WeirdEngine::Tools::SceneEd
{
	const char* BackgroundEditorView::defaultCustomBackgroundTemplate()
	{
		return "vec3 getBackground(vec2 uv, vec2 worldPos)\n"
			   "{\n"
			   "    float t = clamp(uv.y * 0.5 + 0.5, 0.0, 1.0);\n"
			   "    return mix(u_bgSecondaryColor.rgb, u_bgPrimaryColor.rgb, t) * u_bgIntensity;\n"
			   "}\n";
	}

	void BackgroundEditorView::syncBufferFromBackground(const std::string& code)
	{
		m_lastSyncedCode = code;
		m_shaderSynced = true;
		std::snprintf(m_shaderBuf, sizeof(m_shaderBuf), "%s", code.c_str());
	}

	bool BackgroundEditorView::renderShaderControls(EditorContext& ctx, bool expandedWindow)
	{
		auto& bg = ctx.services->render().getBackground();
		if (!m_shaderSynced || m_lastSyncedCode != bg.customShaderCode)
		{
			syncBufferFromBackground(bg.customShaderCode);
		}

		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		ImGui::TextWrapped("vec3 getBackground(vec2 uv, vec2 worldPos)");
		ImGui::PopStyleColor();
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Available uniforms:\n"
							  "  u_time, u_resolution, u_camMatrix\n"
							  "  u_bgPrimaryColor, u_bgSecondaryColor\n"
							  "  u_bgScale, u_bgIntensity, u_bgParallax");
		}

		const float footerH = expandedWindow ? 32.0f : 30.0f;
		const float minH = expandedWindow ? 200.0f : 220.0f;
		const float inputH = (std::max)(minH, ImGui::GetContentRegionAvail().y - footerH);
		const char* inputId = expandedWindow ? "##CustomBackgroundGLSLWindow" : "##CustomBackgroundGLSL";
		ImGuiInputTextFlags inputFlags = ImGuiInputTextFlags_AllowTabInput;
		if (!expandedWindow)
		{
			inputFlags |= ImGuiInputTextFlags_WordWrap;
		}
		ImGui::InputTextMultiline(inputId, m_shaderBuf, sizeof(m_shaderBuf), ImVec2(-1.0f, inputH), inputFlags);

		const bool hasUnapplied = (bg.customShaderCode != m_shaderBuf);
		const char* applyLabel = hasUnapplied ? "Apply Shader*" : "Apply Shader";
		bool applied = false;

		if (expandedWindow)
		{
			const float btnW = 140.0f;
			if (ImGui::Button(applyLabel, ImVec2(btnW, 24.0f)))
			{
				bg.customShaderCode = m_shaderBuf;
				m_lastSyncedCode = bg.customShaderCode;
				ctx.isSceneDirty = true;
				applied = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Reset Template", ImVec2(btnW, 24.0f)))
			{
				bg.customShaderCode = defaultCustomBackgroundTemplate();
				syncBufferFromBackground(bg.customShaderCode);
				ctx.isSceneDirty = true;
				applied = true;
			}
		}
		else
		{
			const float expandW = 76.0f;
			const float availW = ImGui::GetContentRegionAvail().x;
			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float applyW = (std::max)(80.0f, availW - expandW - spacing);
			if (ImGui::Button(applyLabel, ImVec2(applyW, 22.0f)))
			{
				bg.customShaderCode = m_shaderBuf;
				m_lastSyncedCode = bg.customShaderCode;
				ctx.isSceneDirty = true;
				applied = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Expand...", ImVec2(expandW, 22.0f)))
			{
				m_shaderWindowOpen = true;
			}
		}

		return applied;
	}

	void BackgroundEditorView::renderBackgroundTab(EditorContext& ctx)
	{
		if (ctx.services == nullptr)
		{
			return;
		}

		auto& bg = ctx.services->render().getBackground();

		ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Scene Background");
		ImGui::Separator();

		static constexpr const char* bgTypes[] = {"Solid", "Grid", "Checkers", "Sky", "Custom"};
		constexpr int bgTypeCount = static_cast<int>(std::size(bgTypes));
		int bgTypeIdx = static_cast<int>(bg.type);
		if (bgTypeIdx < 0 || bgTypeIdx >= bgTypeCount)
		{
			bgTypeIdx = static_cast<int>(BackgroundType::Grid);
		}

		if (ImGui::Combo("Type##BackgroundType", &bgTypeIdx, bgTypes, bgTypeCount))
		{
			bg.type = static_cast<BackgroundType>(bgTypeIdx);
			if (bg.type == BackgroundType::Custom && bg.customShaderCode.empty())
			{
				bg.customShaderCode = defaultCustomBackgroundTemplate();
				syncBufferFromBackground(bg.customShaderCode);
			}
			ctx.isSceneDirty = true;
		}

		auto renderUniformControls = [&]()
		{
			if (ImGui::ColorEdit4("Primary Color##BgPrimary", &bg.primaryColor[0], ImGuiColorEditFlags_AlphaBar))
			{
				ctx.isSceneDirty = true;
			}
			if (bg.type != BackgroundType::Solid)
			{
				if (ImGui::ColorEdit4("Secondary Color##BgSecondary", &bg.secondaryColor[0],
									  ImGuiColorEditFlags_AlphaBar))
				{
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Scale##BgScale", &bg.scale, 0.05f, 0.01f, 100.0f))
				{
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Intensity##BgIntensity", &bg.intensity, 0.05f, 0.0f, 10.0f))
				{
					ctx.isSceneDirty = true;
				}
				if (ImGui::SliderFloat("Parallax##BgParallax", &bg.parallax, 0.0f, 1.0f))
				{
					ctx.isSceneDirty = true;
				}
			}
		};

		if (bg.type != BackgroundType::Custom)
		{
			renderUniformControls();
			ImGui::Spacing();
			if (ImGui::Button("Reset to Default##BgReset", ImVec2(-1.0f, 22.0f)))
			{
				bg = BackgroundParams{};
				bg.parallax = 1.0f;
				m_shaderSynced = false;
				ctx.isSceneDirty = true;
			}
		}
		else
		{
			if (ImGui::CollapsingHeader("Shader Uniforms"))
			{
				renderUniformControls();
			}
			ImGui::Spacing();
			renderShaderControls(ctx, false);
		}
	}

	void BackgroundEditorView::renderShaderEditorWindow(EditorContext& ctx)
	{
		if (!m_shaderWindowOpen || ctx.services == nullptr)
		{
			return;
		}

		const auto& bg = ctx.services->render().getBackground();
		if (bg.type != BackgroundType::Custom)
		{
			return;
		}

		ImGui::SetNextWindowSize(ImVec2(680.0f, 480.0f), ImGuiCond_FirstUseEver);
		if (ImGui::Begin("Custom Background Shader", &m_shaderWindowOpen))
		{
			renderShaderControls(ctx, true);
		}
		ImGui::End();
	}
} // namespace WeirdEngine::Tools::SceneEd
