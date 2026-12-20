#include "markdown_viewer_plugin.hpp"

#include <tc4/pluginsdk/manifest.hpp>

#include <catch2/catch_test_macros.hpp>

#include <QByteArray>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

#include <sys/stat.h>

namespace fs = std::filesystem;
using namespace tc4::samples::markdown;

namespace {
QByteArray readAll(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return QByteArray::fromStdString(bytes);
}
} // namespace

TEST_CASE("the built bundle holds regular files only, in the expected layout", "[bundle]") {
    const fs::path bundle = MARKDOWN_BUNDLE_DIR;
    REQUIRE(fs::is_directory(fs::symlink_status(bundle)));
    std::set<std::string> files;
    for (const auto &entry : fs::recursive_directory_iterator(bundle)) {
        const fs::file_status status = fs::symlink_status(entry.path());
        CAPTURE(entry.path().string());
        CHECK_FALSE(fs::is_symlink(status));
        CHECK((fs::is_regular_file(status) || fs::is_directory(status)));
        if (fs::is_regular_file(status)) {
            files.insert(fs::relative(entry.path(), bundle).generic_string());
        }
    }
    CHECK(files == std::set<std::string>{"Contents/Linux/Markdown", "Contents/Resources/manifest.json"});

    struct stat info {};
    REQUIRE(::lstat((bundle / "Contents/Linux/Markdown").c_str(), &info) == 0);
    CHECK((info.st_mode & 07777) == 0755);
}

TEST_CASE("the manifest parses and matches the running plugin", "[bundle]") {
    for (const fs::path &manifestPath :
         {fs::path(MARKDOWN_BUNDLE_DIR) / "Contents/Resources/manifest.json",
          fs::path(MARKDOWN_MANIFEST_PATH)}) {
        CAPTURE(manifestPath.string());
        const QByteArray bytes = readAll(manifestPath);
        CHECK_FALSE(tc4::pluginsdk::manifestProblem(bytes));
        const auto manifest = tc4::pluginsdk::parseManifest(bytes);
        REQUIRE(manifest);
        CHECK(manifest->id == kPluginId);
        CHECK(manifest->displayName == kDisplayName);
        CHECK(manifest->types == std::vector{tc4::pluginsdk::PluginType::Viewer});
        CHECK(manifest->executable == std::optional<std::string>{"Markdown"});
        CHECK(manifest->extensions.empty());
    }
}
