#pragma once

#include <tc4/pluginsdk/host_services.hpp>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace tc4::samples::markdown::testutil {

// A private temporary directory (mkdtemp), removed with its contents.
class TempDir {
  public:
    TempDir() {
        const char *base = std::getenv("TMPDIR");
        std::string pattern =
            std::string(base != nullptr && *base != '\0' ? base : "/tmp") + "/markdown-test-XXXXXX";
        if (::mkdtemp(pattern.data()) == nullptr) {
            throw std::runtime_error("mkdtemp failed");
        }
        path_ = pattern;
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::permissions(path_, std::filesystem::perms::owner_all,
                                     std::filesystem::perm_options::add, ignored);
        for (const auto &entry : std::filesystem::recursive_directory_iterator(path_, ignored)) {
            std::filesystem::permissions(entry.path(), std::filesystem::perms::owner_all,
                                         std::filesystem::perm_options::add, ignored);
        }
        std::filesystem::remove_all(path_, ignored);
    }
    TempDir(const TempDir &) = delete;
    TempDir &operator=(const TempDir &) = delete;
    TempDir(TempDir &&) = delete;
    TempDir &operator=(TempDir &&) = delete;

    [[nodiscard]] std::string path(std::string_view name) const {
        return (path_ / std::string(name)).string();
    }

    std::string write(std::string_view name, std::string_view bytes) const {
        const std::string file = path(name);
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            throw std::runtime_error("cannot write " + file);
        }
        return file;
    }

  private:
    std::filesystem::path path_;
};

// HostServices for direct (non-wire) calls, recording what the plugin asks.
class FakeHostServices final : public pluginsdk::HostServices {
  public:
    explicit FakeHostServices(int granted = 0) : granted_(granted) {}

    bool report(const pluginsdk::Progress &progress) override {
        ++reports;
        lastProgress = progress;
        return reportResult;
    }
    bool keepAlive() override {
        ++keepAlives;
        return keepAliveResult && !isCancelled();
    }
    [[nodiscard]] int grantedServices() const noexcept override { return granted_; }
    [[nodiscard]] std::stop_token stopToken() const noexcept override { return stop.get_token(); }
    void log(const pluginsdk::LogEvent & /*event*/) override {}
    std::optional<std::string> request(const pluginsdk::Prompt & /*prompt*/) override {
        return std::nullopt;
    }
    std::optional<std::string> secret(const pluginsdk::SecretOperation & /*operation*/) override {
        return std::nullopt;
    }

    std::stop_source stop;
    std::atomic<int> reports{0};
    std::atomic<int> keepAlives{0};
    bool reportResult = true;
    bool keepAliveResult = true;
    std::optional<pluginsdk::Progress> lastProgress;

  private:
    int granted_;
};

// A ~`bytes`-sized Markdown document made of headings, paragraphs and lists.
inline std::string generatedDocument(std::size_t bytes) {
    std::string doc;
    doc.reserve(bytes + 256);
    std::size_t n = 0;
    while (doc.size() < bytes) {
        doc += "## Section " + std::to_string(n) + "\n\nSome *emphasis*, **strong** text and `code`.\n\n";
        doc += "- item one\n- item two with a [link](https://example.com/" + std::to_string(n) +
               ")\n\n";
        ++n;
    }
    return doc;
}

// A document whose HTML is about six times its size: every '"' becomes
// "&quot;". 3 MiB of it (under the 4 MiB source cap) renders past 16 MiB.
inline std::string escapeExpansionDocument(std::size_t bytes) {
    std::string line(1023, '"');
    line.push_back('\n');
    std::string doc;
    doc.reserve(bytes + line.size());
    while (doc.size() < bytes) {
        doc += line;
    }
    return doc;
}

// A reference-link expansion bomb: one long safe URL, referenced `uses` times.
// libcmark (0.30+) itself stops resolving references once their expansion
// exceeds max(document size, 100 KB); the rest stay literal text.
inline std::string referenceLinkBomb(std::size_t urlBytes, std::size_t uses) {
    std::string url = "https://example.com/";
    url.append(urlBytes > url.size() ? urlBytes - url.size() : 0, 'a');
    std::string doc = "[a]: <" + url + ">\n\n";
    doc.reserve(doc.size() + uses * 4);
    for (std::size_t i = 0; i < uses; ++i) {
        doc += "[a] ";
    }
    doc += "\n";
    return doc;
}

} // namespace tc4::samples::markdown::testutil
