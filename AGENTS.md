# tc4linux-sample-markdown — Repository Guide

## Purpose & Architecture

`lagueux/tc4linux-sample-markdown` is the public, MIT-licensed reference **Viewer plugin** (`.WLX` equivalent) sample for **tc4linux**. Built on [`lagueux/tc4linux-plugin-sdk`](https://github.com/lagueux/tc4linux-plugin-sdk), it renders CommonMark Markdown files cleanly inside tc4linux's Lister (`F3`) and Quick View (`Ctrl+Q`) panes in both dark and light themes.

### Current Repository State
- This repository is currently scaffolded with `LICENSE` and root agent configuration files only. No `CMakeLists.txt`, `make-plugin.sh`, source tree, or GitHub Actions workflows are committed yet.
- Initial implementation (blocked on `lagueux/tc4linux-plugin-sdk` `1.0.0`) is tracked in [`lagueux/tc4linux-sample-markdown#1`](https://github.com/lagueux/tc4linux-sample-markdown/issues/1).

### Target Architecture
- **Plugin Role:** Out-of-process `ViewerPlugin` running on `PluginServer` over the SDK 2 length-prefixed JSON `stdin`/`stdout` wire protocol (`viewer.priority` and `viewer.render`).
- **Renderer:** Pure, unit-testable `MarkdownRenderer` powered by `libcmark`:
  - **Priority rules:** `.md`, `.markdown`, and `.mdown` return `Preferred`; files whose 8 KiB prefix looks like Markdown return `Fallback`; all others return `Decline`.
  - **Theme-agnostic HTML:** Outputs clean HTML targeting `QTextBrowser`'s CSS 2.1 subset (`h1..h6`, `p`, `strong`/`em`/`del`, `ul`/`ol`/`li`, `blockquote`, `pre`/`code`, `hr`, `a`, `table`, Unicode `☐`/`☑` task items) with **no hardcoded light/dark foreground colours**, letting `tc4linux`'s `PluginHTMLTheme` style it automatically.
  - **Cancellation & Keep-Alives:** Honors `std::stop_token` cancellation and sends negotiated keep-alive frames during long `viewer.render` calls.
- **Bundle Output:** `make-plugin.sh` assembles an unpacked universal `Markdown.tcplugin/` directory (`Contents/Resources/manifest.json` + `Contents/Linux/Markdown`, optional detached Ed25519 minisign seal, zero symlinks) with output destination configurable via `OUT_DIR`.
- **Stack:** C++23, `Qt6::Core` (no `Qt6::Widgets`), `tc4::pluginsdk` (`1.0.0` via CMake `FetchContent` / `find_package`), `libcmark`, CMake >= 3.22, Ninja, Catch2, `x86_64` Linux.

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

This repository does not yet contain `CMakeLists.txt`, `make-plugin.sh`, or `.github/workflows/`. Update this section with the exact verified commands when [`#1`](https://github.com/lagueux/tc4linux-sample-markdown/issues/1) lands.

### Linux Toolchain & Distro Dependencies
- **Compiler & Build Tools:** GCC >= 12 or Clang (C++23), CMake >= 3.22, Ninja
- **System Libraries:**
  - Ubuntu 26.04: `qt6-base-dev`, `libcmark-dev`
  - Fedora 43: `qt6-qtbase-devel`, `cmark-devel`
- **SDK & Tests:** `lagueux/tc4linux-plugin-sdk` `1.0.0` (`FetchContent` / `find_package`), Catch2
- **CI:** No GitHub Actions workflows are configured yet.

### Expected Build, Test & Packaging Workflow (once `#1` lands)
```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
./make-plugin.sh
```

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
- **Symlink-free `.tcplugin` bundle:** `Markdown.tcplugin/` must contain only regular files and directories (`Contents/Resources/manifest.json` and owner-executable `Contents/Linux/Markdown`); `tc4linux` rejects any bundle containing symlinks or special files.
