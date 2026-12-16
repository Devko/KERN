# Building the KERN control guide

The [three-page PDF](kern-cheatsheet.pdf) covers the panel, pads and knob pages. The [full map](bindings.md) includes the touchscreen-only step event.

From the repository root, run `make -C kern` with the usual desktop dependencies and Python 3. The desktop build checks the compiled binding table, regenerates the text and diagrams in memory and compares them with the tracked files. It also checks the PDF against a SHA-256 receipt covering the print HTML, both Inter fonts and the printed bytes. On success it writes the guide to the build directory under `cheatsheet/`. The HTML references the repository fonts. Use the PDF for sharing.

## Changing a control

1. Edit the binding in `kern/personalities/step/bindings.cpp` and update the descriptions and diagrams in `docs/tools/cheatsheet.py`. Check the handwritten summaries when changing behavior without changing a binding.
2. With Node and Playwright installed and Chromium available to Playwright, run `make -C kern cheatsheet`. For a local Chromium executable, set `KERN_CHROMIUM` to its absolute path. This refreshes `bindings.txt`, prints the PDF and writes the generated files and receipt. Resolve any uncovered keys or overflowing labels and rerun. A failed print leaves the previous PDF intact.
3. Run `make -C kern guide-test`. Inspect the PDF at A4 landscape size, including shortcuts, page breaks and fonts. Commit the generator, changed sources and generated files together.

For a quick check without compiling, run `python3 docs/tools/cheatsheet.py --check`. This compares the published files against the existing dump. Only the compiled test checks that dump against the C++ bindings. Cross-builds and standalone source bundles remain independent of Playwright.
