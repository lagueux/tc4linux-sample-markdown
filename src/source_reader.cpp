#include "source_reader.hpp"

#include <tc4/pluginsdk/wire.hpp>

#include <cerrno>
#include <cstdio>
#include <system_error>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace tc4::samples::markdown {

using pluginsdk::ErrorKind;
using pluginsdk::PluginError;

namespace {

class Fd {
  public:
    explicit Fd(int fd) noexcept : fd_(fd) {}
    ~Fd() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    Fd(Fd &&) = delete;
    Fd &operator=(Fd &&) = delete;
    [[nodiscard]] int get() const noexcept { return fd_; }

  private:
    int fd_;
};

[[noreturn]] void throwForErrno(int err, const std::string &path) {
    switch (err) {
    case ENOENT:
    case ENOTDIR:
        throw PluginError(ErrorKind::NotFound, path);
    case EACCES:
    case EPERM:
        throw PluginError(ErrorKind::PermissionDenied, path);
    default:
        throw PluginError(ErrorKind::Failed,
                          path + ": " + std::error_code(err, std::generic_category()).message());
    }
}

} // namespace

std::size_t safeCutPoint(std::string_view bytes) noexcept {
    const std::size_t newline = bytes.rfind('\n');
    if (newline != std::string_view::npos) {
        return newline + 1;
    }
    // One long line: step back over a trailing incomplete character.
    std::size_t end = bytes.size();
    std::size_t continuation = 0;
    while (end > 0 && continuation < 3 &&
           (static_cast<unsigned char>(bytes[end - 1]) & 0xC0U) == 0x80U) {
        --end;
        ++continuation;
    }
    if (end == 0) {
        return bytes.size(); // not UTF-8 at all; libcmark will replace it
    }
    const auto lead = static_cast<unsigned char>(bytes[end - 1]);
    std::size_t length = 1;
    if (lead >= 0xC0 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
    } else if (lead >= 0xF0 && lead <= 0xF7) {
        length = 4;
    }
    if (length > 1 && continuation + 1 < length) {
        return end - 1; // drop the incomplete character
    }
    return bytes.size();
}

std::string formatBytes(std::uint64_t bytes) {
    constexpr std::uint64_t kKiB = 1024;
    constexpr std::uint64_t kMiB = kKiB * 1024;
    const auto format = [](std::uint64_t value, std::uint64_t unit, const char *name) {
        if (value % unit == 0) {
            return std::to_string(value / unit) + " " + name;
        }
        const std::uint64_t tenths = (value * 10 + unit / 2) / unit;
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " " + name;
    };
    if (bytes >= kMiB) {
        return format(bytes, kMiB, "MiB");
    }
    if (bytes >= kKiB) {
        return format(bytes, kKiB, "KiB");
    }
    return std::to_string(bytes) + " bytes";
}

SourceText readSource(const std::string &path, std::size_t maxBytes, const ReadProgress &progress) {
    const Fd fd{::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK)};
    if (fd.get() < 0) {
        throwForErrno(errno, path);
    }
    struct stat info {};
    if (::fstat(fd.get(), &info) != 0) {
        throwForErrno(errno, path);
    }
    if (!S_ISREG(info.st_mode)) {
        throw PluginError(ErrorKind::NotSupported, path + ": not a regular file");
    }

    SourceText source;
    source.statSize = info.st_size > 0 ? static_cast<std::uint64_t>(info.st_size) : 0;
    const std::optional<std::uint64_t> total =
        source.statSize > 0 ? std::optional<std::uint64_t>{source.statSize} : std::nullopt;

    // One byte past the cap tells "exactly the cap" from "more than the cap",
    // even when st_size is 0 or wrong.
    const std::size_t limit = maxBytes + 1;
    std::string &bytes = source.bytes;
    while (bytes.size() < limit) {
        const std::size_t want = std::min(kReadChunkBytes, limit - bytes.size());
        const std::size_t old = bytes.size();
        bytes.resize(old + want);
        const ssize_t got = ::read(fd.get(), bytes.data() + old, want);
        if (got < 0) {
            const int err = errno;
            bytes.resize(old);
            if (err == EINTR) {
                continue;
            }
            throwForErrno(err, path);
        }
        bytes.resize(old + static_cast<std::size_t>(got));
        if (progress) {
            progress(bytes.size(), total);
        }
        if (got == 0) {
            break;
        }
    }
    if (bytes.size() > maxBytes) {
        source.truncated = true;
        bytes.resize(maxBytes);
        bytes.resize(safeCutPoint(bytes));
    }
    return source;
}

} // namespace tc4::samples::markdown
