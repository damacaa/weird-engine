#pragma once

#include <json/json.h>
#include <string>

namespace WeirdEngine
{
	namespace detail
	{
		inline bool shouldExpandCompactJson(const nlohmann::json& j, int depth)
		{
			if (j.is_array())
			{
				if (j.empty())
				{
					return false;
				}
				for (const auto& el : j)
				{
					if (el.is_object() || el.is_array())
					{
						return true;
					}
				}
				return false;
			}
			if (j.is_object())
			{
				if (j.empty())
				{
					return false;
				}
				if (depth == 0)
				{
					return true;
				}
				for (const auto& [_, v] : j.items())
				{
					if (v.is_object() || shouldExpandCompactJson(v, depth + 1))
					{
						return true;
					}
				}
				return false;
			}
			return false;
		}

		inline void appendCompactIndent(std::string& out, int depth, int indentWidth)
		{
			if (depth > 0 && indentWidth > 0)
			{
				out.append(static_cast<size_t>(depth * indentWidth), ' ');
			}
		}

		inline void appendCompactJson(std::string& out, const nlohmann::json& j, int depth, int indentWidth,
									  bool allowExpand)
		{
			if (!allowExpand || !shouldExpandCompactJson(j, depth))
			{
				out += j.dump();
				return;
			}

			if (j.is_array())
			{
				out += "[\n";
				for (size_t i = 0; i < j.size(); ++i)
				{
					appendCompactIndent(out, depth + 1, indentWidth);
					// Keep each array element (entity, node, link, constraint, material, name) on one line.
					appendCompactJson(out, j[i], depth + 1, indentWidth, false);
					if (i + 1 < j.size())
					{
						out += ',';
					}
					out += '\n';
				}
				appendCompactIndent(out, depth, indentWidth);
				out += ']';
				return;
			}

			out += "{\n";
			size_t idx = 0;
			const size_t count = j.size();
			for (const auto& [k, v] : j.items())
			{
				appendCompactIndent(out, depth + 1, indentWidth);
				out += nlohmann::json(k).dump();
				out += ": ";
				appendCompactJson(out, v, depth + 1, indentWidth, true);
				if (++idx < count)
				{
					out += ',';
				}
				out += '\n';
			}
			appendCompactIndent(out, depth, indentWidth);
			out += '}';
		}
	} // namespace detail

	/// Formats JSON with consistent indentation for top-level/container objects,
	/// one line per element in object/nested arrays, and inline primitive arrays.
	inline std::string dumpCompactJson(const nlohmann::json& j, int indentWidth = 2)
	{
		std::string out;
		out.reserve(4096);
		detail::appendCompactJson(out, j, 0, indentWidth, true);
		out += '\n';
		return out;
	}
} // namespace WeirdEngine
