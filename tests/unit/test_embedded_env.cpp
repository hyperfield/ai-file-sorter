#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "EmbeddedEnv.hpp"
#include "TestHelpers.hpp"
#include "Utils.hpp"

#include <cstdlib>
#include <fstream>

TEST_CASE("Embedded environment accepts LF CRLF blank lines and indented comments", "[embedded-env]")
{
    const auto newline = GENERATE(std::string("\n"), std::string("\r\n"));
    TempDir directory;
    const auto path = directory.path() / "fixture.env";
    EnvVarGuard value("AI_FILE_SORTER_TEST_EMBEDDED_VALUE", "previous");
    {
        std::ofstream file(path, std::ios::binary);
        file << "# comment" << newline << newline << " \t " << newline
             << "  # indented comment" << newline
             << " AI_FILE_SORTER_TEST_EMBEDDED_VALUE = value with spaces " << newline;
        REQUIRE(file.good());
    }
    REQUIRE_NOTHROW(EmbeddedEnv(Utils::path_to_utf8(path)).load_env());
    REQUIRE(std::getenv("AI_FILE_SORTER_TEST_EMBEDDED_VALUE"));
    CHECK(std::string(std::getenv("AI_FILE_SORTER_TEST_EMBEDDED_VALUE")) == "value with spaces");
}

TEST_CASE("Embedded environment rejects malformed nonempty lines", "[embedded-env]")
{
    TempDir directory;
    const auto path = directory.path() / "invalid.env";
    {
        std::ofstream file(path, std::ios::binary);
        file << "not an assignment\r\n";
        REQUIRE(file.good());
    }
    CHECK_THROWS_AS(EmbeddedEnv(Utils::path_to_utf8(path)).load_env(), std::runtime_error);
}
