#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "weird-engine/ecs/Entity.h"

namespace WeirdEngine
{
	enum class ShapeParamBindingSource : uint8_t
	{
		None = 0,
		PosX,
		PosY,
		PosZ,
		RotZ,
		MidPosX,
		MidPosY,
		LocalPosX,
		LocalPosY,
		AngleFromRight,
		AngleFromUp,
		Distance,
		ShapeParam
	};

	inline bool bindingUsesShapeParam(ShapeParamBindingSource src) noexcept
	{
		return src == ShapeParamBindingSource::ShapeParam;
	}

	inline bool bindingUsesEntityB(ShapeParamBindingSource src) noexcept
	{
		switch (src)
		{
			case ShapeParamBindingSource::MidPosX:
			case ShapeParamBindingSource::MidPosY:
			case ShapeParamBindingSource::LocalPosX:
			case ShapeParamBindingSource::LocalPosY:
			case ShapeParamBindingSource::AngleFromRight:
			case ShapeParamBindingSource::AngleFromUp:
			case ShapeParamBindingSource::Distance:
				return true;
			default:
				return false;
		}
	}

	inline const char* shapeParamBindingSourceToString(ShapeParamBindingSource src) noexcept
	{
		switch (src)
		{
			case ShapeParamBindingSource::None:
				return "None";
			case ShapeParamBindingSource::PosX:
				return "PosX";
			case ShapeParamBindingSource::PosY:
				return "PosY";
			case ShapeParamBindingSource::PosZ:
				return "PosZ";
			case ShapeParamBindingSource::RotZ:
				return "RotZ";
			case ShapeParamBindingSource::MidPosX:
				return "MidPosX";
			case ShapeParamBindingSource::MidPosY:
				return "MidPosY";
			case ShapeParamBindingSource::LocalPosX:
				return "LocalPosX";
			case ShapeParamBindingSource::LocalPosY:
				return "LocalPosY";
			case ShapeParamBindingSource::AngleFromRight:
				return "AngleFromRight";
			case ShapeParamBindingSource::AngleFromUp:
				return "AngleFromUp";
			case ShapeParamBindingSource::Distance:
				return "Distance";
			case ShapeParamBindingSource::ShapeParam:
				return "ShapeParam";
			default:
				return "None";
		}
	}

	inline bool shapeParamBindingSourceFromString(std::string_view name, ShapeParamBindingSource& out) noexcept
	{
		if (name == "None")
		{
			out = ShapeParamBindingSource::None;
			return true;
		}
		if (name == "PosX")
		{
			out = ShapeParamBindingSource::PosX;
			return true;
		}
		if (name == "PosY")
		{
			out = ShapeParamBindingSource::PosY;
			return true;
		}
		if (name == "PosZ")
		{
			out = ShapeParamBindingSource::PosZ;
			return true;
		}
		if (name == "RotZ")
		{
			out = ShapeParamBindingSource::RotZ;
			return true;
		}
		if (name == "MidPosX")
		{
			out = ShapeParamBindingSource::MidPosX;
			return true;
		}
		if (name == "MidPosY")
		{
			out = ShapeParamBindingSource::MidPosY;
			return true;
		}
		if (name == "LocalPosX")
		{
			out = ShapeParamBindingSource::LocalPosX;
			return true;
		}
		if (name == "LocalPosY")
		{
			out = ShapeParamBindingSource::LocalPosY;
			return true;
		}
		if (name == "AngleFromRight")
		{
			out = ShapeParamBindingSource::AngleFromRight;
			return true;
		}
		if (name == "AngleFromUp")
		{
			out = ShapeParamBindingSource::AngleFromUp;
			return true;
		}
		if (name == "Distance")
		{
			out = ShapeParamBindingSource::Distance;
			return true;
		}
		if (name == "ShapeParam")
		{
			out = ShapeParamBindingSource::ShapeParam;
			return true;
		}
		return false;
	}

	struct ShapeParamBinding
	{
		Entity entityA = INVALID_ENTITY; // INVALID_ENTITY = self (owner entity)
		Entity entityB = INVALID_ENTITY; // Second entity for 2-transform modes
		ShapeParamBindingSource source = ShapeParamBindingSource::None;
		uint8_t sourceParam = 0; // Source Shape::parameters index (0..7) for ShapeParam
		uint16_t flags = 0;		 // Explicit zero padding / reserved flags for deterministic binary snapshots
		float offset = 0.0f;	 // Additive offset; for LocalPosX/Y: local X along (A -> B)
		float offsetY = 0.0f;	 // For LocalPosX/Y: local Y perp (+90 deg CCW from A -> B)
		float scale = 1.0f;		 // Multiplier; for MidPosX/Y: lerp t (default 0.5)
	};

	struct ShapeParamBindings
	{
		static constexpr size_t MAX_SLOTS = 8;
		std::array<ShapeParamBinding, MAX_SLOTS> slots{};

		bool isSlotBound(size_t index) const noexcept
		{
			return index < MAX_SLOTS && slots[index].source != ShapeParamBindingSource::None;
		}

		bool hasAnyBinding() const noexcept
		{
			for (const auto& s : slots)
			{
				if (s.source != ShapeParamBindingSource::None)
				{
					return true;
				}
			}
			return false;
		}

		bool clearReferencesTo(Entity entity) noexcept
		{
			if (entity == INVALID_ENTITY)
			{
				return false;
			}
			bool cleared = false;
			for (auto& s : slots)
			{
				if (s.source == ShapeParamBindingSource::None)
				{
					continue;
				}
				if (s.entityA == entity || (bindingUsesEntityB(s.source) && s.entityB == entity))
				{
					s = ShapeParamBinding{};
					cleared = true;
				}
			}
			return cleared;
		}
	};

	static_assert(std::is_trivially_copyable_v<ShapeParamBinding>,
				  "ShapeParamBinding must remain trivially copyable for binary snapshots.");
	static_assert(std::is_trivially_copyable_v<ShapeParamBindings>,
				  "ShapeParamBindings must remain trivially copyable for binary snapshots.");
} // namespace WeirdEngine
