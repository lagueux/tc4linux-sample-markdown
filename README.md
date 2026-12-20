# tc4linux Markdown plugin (viewer sample)

A tc4linux viewer plugin built against
[tc4linux-plugin-sdk](https://github.com/lagueux/tc4linux-plugin-sdk) 1.0.0:
Markdown files render as a formatted page in Lister (F3) and Quick View
(Ctrl+Q), in both light and dark themes.

## Build and install

Install a C++23 compiler, CMake ≥ 3.22, Ninja, pkg-config, Qt 6 and libcmark:

| Distribution | Packages |
|---|---|
| Ubuntu 24.04 / 26.04 | `sudo apt install g++ cmake ninja-build pkg-config qt6-base-dev libcmark-dev` |
| Fedora 43 | `sudo dnf install gcc-c++ cmake ninja-build pkgconf qt6-qtbase-devel cmark-devel` |

Then:

```
./make-plugin.sh            # release build (what you would ship)
./make-plugin.sh debug      # faster build, for iterating
```

That builds `Markdown.tc4lplugin` and copies it to `OUT_DIR`. The script
prints the resolved folder. By default that is
`$HOME/Developer/tc4/tc4linux-plugins-uat`; set `OUT_DIR=/somewhere/else` to
change it. In tc4linux open **Configuration ▸ Plugins ▸ Install…**, choose
the bundle, then switch it on.

CMake fetches the SDK (pinned to the 1.0.0 commit) and, for tests, Catch2.
Extra arguments after `release`/`debug` go to CMake, for example to build
offline from a local SDK checkout:

```
./make-plugin.sh release -DFETCHCONTENT_SOURCE_DIR_TC4PLUGINSDK=/path/to/tc4linux-plugin-sdk
```

To run the tests:

```
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

### Sealing the bundle

An unsigned bundle runs in tc4linux after a one-time **Trust Anyway…**. To
seal it instead, create a minisign key pair once (`minisign -G`), then:

```
MINISIGN_SECRET_KEY=~/.minisign/markdown.key \
MINISIGN_PUBLIC_KEY=~/.minisign/markdown.pub ./make-plugin.sh
```

The script writes `Contents/CHECKSUMS` (a SHA-256 line for every file in the
bundle) and signs it as `Contents/CHECKSUMS.minisig`. Put the `.pub` file in
tc4linux's `plugins/trusted-keys/` folder so the bundle loads as trusted. A
build without the variable never keeps a seal from an earlier signed build.

### The libcmark runtime

`Contents/Linux/Markdown` links the distribution's shared libcmark, and
libcmark puts its full version in the library name: `libcmark.so.0.30.2` on
Ubuntu 24.04 and 26.04 (package `libcmark0.30.2`), `libcmark.so.0.30.3` on
Fedora 43 (package `cmark-lib`), and newer releases move on (0.31.x). So a
bundle runs where the same libcmark runtime is installed: build it on the
distribution and release you install it on. (Linking `libcmark.a` instead is an option for your own plugin; this
sample stays dynamic.)

## What to look at

A viewer plugin does **not** draw. It converts the file into something the
host already renders and hands that back. That is why it inherits Lister's
find, print, copy and appearance instead of reimplementing them, and why no
view is ever shared across the process boundary.

- `src/main.cpp` hands a `MarkdownViewerPlugin` to `PluginServer`, which runs
  the wire framing, the `hello` handshake, request dispatch, `cancel` and
  keep-alives. stdout belongs to the wire; diagnostics go to stderr.
- `src/markdown_viewer_plugin.cpp` implements `ViewerPlugin`: `priority()`
  says how much the plugin wants a file, `render()` reads it, converts it and
  returns HTML.
- `src/markdown_renderer.cpp` holds the conversion: libcmark parses
  CommonMark and a small, iterative emitter writes the HTML, adding
  GitHub-style tables, `~~strikethrough~~` and `- [ ]` task lists. It is pure
  (no Qt, no SDK) and tested on its own.
- `src/markdown_priority.cpp`, `src/source_reader.cpp` and
  `src/heartbeat.cpp` hold the priority rule, the bounded file read and the
  keep-alive pacing.

A few decisions worth copying into your own viewer:

**Answer honestly about files you half-recognise.** `.md`, `.markdown` and
`.mdown` return `Preferred`. A file that merely *starts* like Markdown (`# `)
returns `Fallback`, which beats a hex dump but loses to anything that really
knows the format. Everything else, and anything with a NUL byte in its first
8 KiB, returns `Decline`.

**Let the host choose the colours.** The page has no colours, no `style`
and no `class` attributes, so tc4linux's palette stylesheet themes it, and
it follows light and dark mode. Stay inside what `QTextBrowser` understands.
For example, strikethrough is `<s>`, because Qt ignores `<del>`.

**A viewer sees untrusted files by definition.** Raw HTML in the document is
dropped, never passed through. Links keep their anchor only for `http`,
`https`, `mailto`, `ftp` and relative targets. Images appear as `[alt text]`
and are never fetched. Everything emitted is escaped.

**Bound your work.** The plugin reads at most 4 MiB; a larger file shows its
beginning and a note saying so. The HTML is capped at 16 MiB *while it is
being written*, so a small file that would expand into a huge page fails fast
with "document too large to preview". It does not exhaust memory or overflow
the 64 MiB wire frame.

**Support cancellation and keep-alives on long renders.** When tc4linux
abandons a file it sends `cancel`. The plugin checks `std::stop_token`
throughout reading, parsing and writing, and stops cleanly. When the host
negotiated keep-alives, the plugin also sends progress frames, at most one
every two seconds.

**Quick View can share the page.** `render()` sees `viewopt::quickView` when
the preview follows the panel cursor. Conversion is fast enough that this
sample returns the same HTML in both modes.

### Differences from the macOS sample

This sample follows
[tc4mac-sample-markdown](https://github.com/lagueux/tc4mac-sample-markdown)'s
rules, with a few Linux refinements:

- the NUL-byte guard in `priority()`;
- a multibyte character cut off at the 512-byte sniff boundary no longer
  makes the prefix look invalid;
- GitHub-style tables, strikethrough and task lists;
- raw HTML blocks are dropped whole rather than tag-stripped.

### Known limits

- A table must start its paragraph (put a blank line before it).
- `\|` inside a table cell still splits the cell.
- Text inside an HTML block, such as a `<details>` body on the same block, is
  not shown.

## Licence

MIT. See `LICENSE`.
