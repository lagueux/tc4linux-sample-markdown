# tc4linux-sample-markdown — Repository Guide

## Purpose & Architecture

`lagueux/tc4linux-sample-markdown` is the public, MIT-licensed reference **Viewer plugin** (`.WLX` equivalent) sample for **tc4linux**. Built on [`lagueux/tc4linux-plugin-sdk`](https://github.com/lagueux/tc4linux-plugin-sdk), it renders CommonMark Markdown files cleanly inside tc4linux's Lister (`F3`) and Quick View (`Ctrl+Q`) panes in both dark and light themes.

### Repository Layout
- `src/` — `markdown_core` (pure: `markdown_priority`, `markdown_renderer`, `html_escape`; libcmark + std only), `markdown_viewer` (SDK adapter: `markdown_viewer_plugin`, `source_reader`, `heartbeat`), `main.cpp` (the `Markdown` executable).
- `tests/` — Catch2 suites: `markdown_tests` (label `unit`: renderer, GFM, safety, reader, heartbeat, adapter, in-process and spawned-binary wire tests, bundle layout) and `markdown_qtgui_tests` (label `qtgui`: `QTextDocument` import, offscreen, built only when `Qt6::Gui` is found). `tests/support/wire_client.hpp` is copied from the SDK's test client.
- `manifest.json`, `make-plugin.sh`, `.github/workflows/ci.yml`, `README.md`.

### Architecture
- **Plugin Role:** Out-of-process `ViewerPlugin` running on `PluginServer` over the SDK 2 length-prefixed JSON `stdin`/`stdout` wire protocol (`viewer.priority` and `viewer.render`).
- **Renderer:** Pure, unit-testable `renderHtml()` on `libcmark` (safe mode) with its own iterative AST-to-HTML emitter:
  - **Priority rules:** `.md`, `.markdown`, and `.mdown` return `Preferred`; files whose first 512 bytes are valid UTF-8 starting with `# ` return `Fallback`; a NUL anywhere in the 8 KiB prefix and everything else return `Decline`.
  - **Theme-agnostic HTML:** Outputs clean HTML targeting `QTextBrowser`'s CSS 2.1 subset (`h1..h6`, `p`, `strong`/`em`/`s`, `ul`/`ol`/`li`, `blockquote`, `pre`/`code`, `hr`, `a`, `table`, Unicode `☐`/`☑` task items) with **no hardcoded light/dark foreground colours**, letting `tc4linux`'s `PluginHTMLTheme` style it automatically. Strikethrough uses `<s>` because Qt's rich-text importer ignores `<del>`.
  - **GFM on plain cmark:** pipe tables, `~~strikethrough~~` and task lists are implemented on the cmark AST (no `cmark-gfm`, which official Fedora does not package).
  - **Safety:** raw HTML blocks are dropped, inline HTML tags dropped, links allowlisted (`http`, `https`, `mailto`, `ftp`, relative), images shown as `[alt]` text, C0 controls replaced; 4 MiB source cap (larger files show their head plus a notice) and an incremental 16 MiB output cap (`document too large to preview`).
  - **Cancellation & Keep-Alives:** Honors `std::stop_token` cancellation and sends rate-limited negotiated keep-alive / progress frames during `viewer.render`.
- **Bundle Output:** `make-plugin.sh` assembles an unpacked universal `Markdown.tc4lplugin/` directory (`Contents/Resources/manifest.json` + `Contents/Linux/Markdown`, optional detached Ed25519 minisign seal, zero symlinks) and copies it to `OUT_DIR` (default `$HOME/Developer/tc4/tc4linux-plugins-uat`).
- **Stack:** C++23, `Qt6::Core` (no `Qt6::Widgets`), `tc4::pluginsdk` `1.0.0` (CMake `FetchContent` pinned to commit `c49251b81e75b3c96a28e90a631e1682cd1edbe6`, or `find_package` with `-DMARKDOWN_USE_INSTALLED_SDK=ON`), `libcmark` (found through pkg-config first), CMake >= 3.22, Ninja, Catch2 v3.16.0, `x86_64` Linux.

## Links

- **Repository:** https://github.com/lagueux/tc4linux-sample-markdown
- **GitHub Project Kanban Board:** https://github.com/users/lagueux/projects/13 (`tc4linux-sdk`)
- **Product Binder:** https://github.com/lagueux/tc4binder
  - Master specification: https://github.com/lagueux/tc4binder/blob/main/tc4--specs.md
  - Linux Plugin System specification (§6): https://github.com/lagueux/tc4binder/blob/main/tc4linux/tc4linux--specs.md#6-plugins
    - §6.1 The wire (`#61-the-wire`), §6.2 Bundle layout (`#62-bundle-layout`), §6.5 Viewer adapter (`#65-the-four-adapters`)
- **Plugin SDK:** https://github.com/lagueux/tc4linux-plugin-sdk
- **Reference macOS Sample:** https://github.com/lagueux/tc4mac-sample-markdown

## Build, Test & Preflight Commands

### Linux Toolchain & Distro Dependencies
- **Compiler & Build Tools:** GCC >= 12 or Clang (C++23), CMake >= 3.22, Ninja, pkg-config
- **System Libraries:**
  - Ubuntu 24.04 / 26.04: `qt6-base-dev`, `libcmark-dev`
  - Fedora 43: `qt6-qtbase-devel`, `cmark-devel`
- **SDK & Tests:** `lagueux/tc4linux-plugin-sdk` `1.0.0` and Catch2 v3.16.0 are fetched by CMake (offline: `-DFETCHCONTENT_SOURCE_DIR_TC4PLUGINSDK=<sdk checkout at 1.0.0>`, `-DFETCHCONTENT_SOURCE_DIR_CATCH2=<extracted Catch2 v3.16.0>`; never commit those local paths).
- **CI:** `.github/workflows/ci.yml` on GitHub-hosted `ubuntu-24.04` only (never a self-hosted runner): GCC (`-Werror`, all tests, `make-plugin.sh`, `shellcheck`), Clang (`-Werror`, all tests), and sanitizers (ASan+UBSan and TSan, `ctest -LE qtgui`).

### Verified Build, Test & Packaging Commands
```sh
cmake -S . -B build/gcc -G Ninja -DMARKDOWN_WERROR=ON
cmake --build build/gcc
ctest --test-dir build/gcc --output-on-failure            # labels: unit, qtgui

cmake -S . -B build/clang -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DMARKDOWN_WERROR=ON
cmake --build build/clang && ctest --test-dir build/clang --output-on-failure

cmake -S . -B build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMARKDOWN_WERROR=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build/asan
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  ctest --test-dir build/asan -LE qtgui --output-on-failure

cmake -S . -B build/tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMARKDOWN_WERROR=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build/tsan
# TSan needs vm.mmap_rnd_bits <= 28 (CI sets it); without sudo, disable ASLR instead:
TSAN_OPTIONS=halt_on_error=1 setarch "$(uname -m)" -R ctest --test-dir build/tsan -LE qtgui --output-on-failure

shellcheck make-plugin.sh
./make-plugin.sh debug && ./make-plugin.sh   # release last; prints the resolved OUT_DIR
```
Tests use `DISCOVERY_MODE PRE_TEST`, so a wrapper around `ctest` (such as `setarch -R`) also covers test discovery.

## Hard Invariants

- **No AI attribution lines:** Never include AI attribution anywhere in commits, PR titles, PR bodies, code, or docs (no AI co-author trailers or tool-attribution footers).
- **Squash-merge only:** Pull requests merge into `main` by squash-merge only.
- **Red -> Green regression test on bug fixes:** Every bug fix must add a regression test proven to fail before the fix and pass after.
- **Never commit secrets:** Never commit tokens, credentials, private signing keys, or `.env`/`.env.local` files.
- **Never run `git clean -x` or `git clean -X`:** They destroy gitignored local tooling directories (`.claude/`, `.codex/`).
- **Public MIT hygiene:** Keep all code, tests, and docs suitable for public MIT distribution; never commit proprietary `tc4linux` internals, internal fault-injection knobs, or machine-specific local paths.
- **Theme-agnostic `QTextBrowser` HTML:** Never emit hardcoded light/dark foreground colours in rendered HTML; stay within `QTextBrowser`'s CSS 2.1 subset so `tc4linux`'s `PluginHTMLTheme` adapts cleanly in both Lister and Quick View.
- **Honest viewer priority:** Claim `Preferred` for `.md`/`.markdown`/`.mdown`, `Fallback` only when the prefix looks like Markdown, and `Decline` for everything else; honor `std::stop_token` cancellation and negotiated keep-alives on `viewer.render`.
- **Wire & stdout discipline:** Never write logs to `stdout` (reserved exclusively for SDK 2 wire frames; log to `stderr`).
- **Symlink-free `.tc4lplugin` bundle:** `Markdown.tc4lplugin/` must contain only regular files and directories (`Contents/Resources/manifest.json` and owner-executable `Contents/Linux/Markdown`); `tc4linux` rejects any bundle containing symlinks or special files.
