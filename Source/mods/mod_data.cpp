#include "mods/mod_data.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace devilution {

namespace {

constexpr uint32_t ModDataFormatVersion = 0;

void AppendLE32(std::string &out, uint32_t value)
{
	for (int shift = 0; shift < 32; shift += 8)
		out.push_back(static_cast<char>((value >> shift) & 0xFF));
}

bool ReadLE32(std::string_view &data, uint32_t &value)
{
	if (data.size() < sizeof(uint32_t))
		return false;
	value = 0;
	for (size_t i = 0; i < sizeof(uint32_t); ++i)
		value |= static_cast<uint32_t>(static_cast<uint8_t>(data[i])) << (8 * i);
	data.remove_prefix(sizeof(uint32_t));
	return true;
}

bool ReadBlock(std::string_view &data, std::string &out)
{
	uint32_t size;
	if (!ReadLE32(data, size) || data.size() < size)
		return false;
	out.assign(data.substr(0, size));
	data.remove_prefix(size);
	return true;
}

void AppendBlock(std::string &out, std::string_view block)
{
	AppendLE32(out, static_cast<uint32_t>(block.size()));
	out.append(block);
}

} // namespace

std::string EncodeModData(const std::vector<ModDataSection> &sections)
{
	std::string out;
	AppendLE32(out, ModDataFormatVersion);
	AppendLE32(out, static_cast<uint32_t>(sections.size()));
	for (const ModDataSection &section : sections) {
		AppendBlock(out, section.name);
		AppendBlock(out, section.payload);
	}
	return out;
}

std::optional<std::vector<ModDataSection>> DecodeModData(std::string_view data)
{
	uint32_t version;
	uint32_t count;
	if (!ReadLE32(data, version) || version > ModDataFormatVersion || !ReadLE32(data, count))
		return std::nullopt;

	std::vector<ModDataSection> sections;
	for (uint32_t i = 0; i < count; ++i) {
		ModDataSection section;
		if (!ReadBlock(data, section.name) || !ReadBlock(data, section.payload))
			return std::nullopt;
		sections.push_back(std::move(section));
	}
	if (!data.empty())
		return std::nullopt;
	return sections;
}

} // namespace devilution
