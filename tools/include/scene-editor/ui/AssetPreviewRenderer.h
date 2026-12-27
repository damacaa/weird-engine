#pragma once

#include "scene-editor/core/EditorContext.h"
#include "weird-engine/math/SDF.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace WeirdEngine::Tools::SceneEd
{
	class AssetPreviewRenderer
	{
	public:
		static constexpr int kPreviewRes = 224;

		AssetPreviewRenderer() = default;
		~AssetPreviewRenderer();

		AssetPreviewRenderer(const AssetPreviewRenderer&) = delete;
		AssetPreviewRenderer& operator=(const AssetPreviewRenderer&) = delete;

		void release();

		void ensurePreview(const std::filesystem::path& assetPath, AssetInfo::Type type, EditorContext& ctx);
		void drawPreviewWidget(float displaySize, bool showClusterOverlay) const;

		bool hasValidPreview() const
		{
			return m_hasPreview && m_textureId != 0;
		}
		bool hasBounds() const
		{
			return m_hasBounds;
		}
		glm::vec2 getBoundsSize() const
		{
			return m_boundsSize;
		}

		// Custom shape metadata
		size_t getNodeCount() const
		{
			return m_nodeCount;
		}
		const Expr& getCompiledShapeExpr() const
		{
			return m_compiledShapeExpr;
		}
		const std::array<float, 8>& getDefaultParams() const
		{
			return m_defaultParams;
		}
		const std::array<std::string, 8>& getParamNames() const
		{
			return m_paramNames;
		}

		// Cluster metadata
		size_t getDotCount() const
		{
			return m_dotCount;
		}
		size_t getFixedDotCount() const
		{
			return m_fixedDotCount;
		}
		size_t getShapeCount() const
		{
			return m_shapeCount;
		}
		size_t getSpringCount() const
		{
			return m_springCount;
		}
		size_t getConstraintCount() const
		{
			return m_constraintCount;
		}
		const std::string& getErrorMessage() const
		{
			return m_errorMessage;
		}

	private:
		struct OverlayLink
		{
			glm::vec2 a{0.0f};
			glm::vec2 b{0.0f};
			bool isSpring = false;
		};

		struct OverlayDot
		{
			glm::vec2 pos{0.0f};
			bool isFixed = false;
			bool isHidden = false;
		};

		void uploadTexture(const std::vector<uint8_t>& rgba);
		bool buildCustomShapePreview(const std::filesystem::path& assetPath, EditorContext& ctx);
		bool buildClusterPreview(const std::filesystem::path& assetPath, EditorContext& ctx);
		static uint64_t computeMaterialsHash(EditorContext& ctx);

		uint32_t m_textureId = 0;
		bool m_hasPreview = false;
		bool m_hasBounds = false;
		std::string m_cachedNormPath;
		AssetInfo::Type m_cachedType = AssetInfo::Type::Other;
		std::filesystem::file_time_type m_cachedWriteTime{};
		uint64_t m_cachedPaletteHash = 0;

		glm::vec2 m_viewCenter{0.0f};
		float m_viewHalfExtent = 1.0f;
		glm::vec2 m_boundsSize{0.0f};
		std::string m_errorMessage;

		// Custom shape metadata
		size_t m_nodeCount = 0;
		Expr m_compiledShapeExpr;
		std::array<float, 8> m_defaultParams{};
		std::array<std::string, 8> m_paramNames{};

		// Cluster metadata & overlay
		size_t m_dotCount = 0;
		size_t m_fixedDotCount = 0;
		size_t m_shapeCount = 0;
		size_t m_springCount = 0;
		size_t m_constraintCount = 0;
		std::vector<OverlayLink> m_overlayLinks;
		std::vector<OverlayDot> m_overlayDots;
	};
} // namespace WeirdEngine::Tools::SceneEd
