#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "mods/mod_data.hpp"

namespace devilution {
namespace {

TEST(ModDataTest, RoundTrip)
{
	const std::vector<ModDataSection> sections {
		{ "alpha", std::string("a\0b", 3) },
		{ "beta", "" },
		{ "gamma", std::string(1000, 'x') },
	};
	const std::optional<std::vector<ModDataSection>> decoded = DecodeModData(EncodeModData(sections));
	ASSERT_TRUE(decoded.has_value());
	EXPECT_EQ(*decoded, sections);
}

TEST(ModDataTest, EmptyContainer)
{
	const std::optional<std::vector<ModDataSection>> decoded = DecodeModData(EncodeModData({}));
	ASSERT_TRUE(decoded.has_value());
	EXPECT_TRUE(decoded->empty());
}

TEST(ModDataTest, RejectsMalformedData)
{
	const std::string valid = EncodeModData({ { "alpha", "payload" } });
	EXPECT_FALSE(DecodeModData("").has_value());
	// Every truncation of a valid container is rejected.
	for (size_t size = 0; size < valid.size(); ++size)
		EXPECT_FALSE(DecodeModData(std::string_view(valid).substr(0, size)).has_value()) << size;
	// Trailing bytes are rejected.
	EXPECT_FALSE(DecodeModData(valid + "x").has_value());
}

TEST(ModDataTest, RejectsNewerFormatVersion)
{
	std::string data = EncodeModData({});
	data[0] = 1;
	EXPECT_FALSE(DecodeModData(data).has_value());
}

} // namespace
} // namespace devilution
