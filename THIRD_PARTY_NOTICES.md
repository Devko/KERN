# Third-party notices

KERN is MIT-licensed ([LICENSE](LICENSE)). It contains or builds on the parts below, each under its own
licence. The card (`make dist`) carries this file and LICENSE in `KERN/share/`, and the font licences beside
the fonts in `KERN/share/assets/fonts/`.

KERN is not affiliated with or endorsed by Akai Professional or inMusic Brands, Inc. Akai Professional, MPC
and Force are trademarks of inMusic Brands, Inc. KERN contains no Akai software, firmware or content.

| Part | Where | Licence | Copyright |
|---|---|---|---|
| enaga-dsp (DSP primitives from Enaga v0.4.0) | `kern/third_party/enaga-dsp/` | MIT | (c) 2026 seawaffle |
| NanoVG (incl. fontstash) | `kern/third_party/nanovg/` | zlib | (c) 2013 Mikko Mononen |
| stb_image, stb_truetype (with NanoVG); stb_image_write | `kern/third_party/nanovg/`, `kern/ui/kit/ext/` | public domain or MIT | (c) 2017 Sean Barrett |
| SDL3 3.4.22 (built from source, shipped on the card as `lib/libSDL3.so.0`) | `kern/tools/build-sdl3-*.sh` | zlib | (C) 1997-2026 Sam Lantinga |
| Monocypher 4.0.2 (Ed25519 signatures and SHA-512 of the online update, vendored unchanged) | `kern/third_party/monocypher/` | BSD-2-Clause or CC0 (`LICENCE.md`) | (c) 2017-2019 Loup Vaillant and contributors |
| CA root certificates for the update download (a subset of the Mozilla CA list as packaged in ca-certificates, public certificates only) | `kern/update/roots.pem` | MPL-2.0 | (c) Mozilla Foundation and the certificate holders |
| Mbed TLS 3.6.8 (TLS 1.2 and 1.3 client of `kern-fetch`; downloaded with a pinned checksum and built by `kern/tools/build-mbedtls.sh`, not in this repository; the card carries its licence as `KERN/share/licenses/mbedtls-LICENSE`) | `kern/tools/build-mbedtls.sh` | Apache-2.0 OR GPL-2.0-or-later; KERN takes it under Apache-2.0 | (c) The Mbed TLS Contributors, Arm Limited |
| STRATA DSP | `kern/machines/` | MIT (`kern/machines/LICENSE.strata`) | (c) 2026 Devko |
| PolyWerk DSP | `kern/third_party/polywerk/` | MIT | (c) 2026 Devko |
| SubWerk DSP | `kern/third_party/subwerk/` | MIT | (c) 2026 Devko |
| KICK, SNARE and HAT models, after Mutable Instruments Plaits (topology and published constants reimplemented, no code copied) | `kern/machines/kick.*`, `snare.*`, `hat.*` | MIT | (c) 2016 Emilie Gillet |
| Inter | `kern/ui/assets/fonts/` | SIL OFL 1.1 (`Inter-OFL.txt`) | (c) 2016 The Inter Project Authors |
| JetBrains Mono | `kern/ui/assets/fonts/` | SIL OFL 1.1 (`JetBrainsMono-OFL.txt`) | (c) 2020 The JetBrains Mono Project Authors |
| B612 Mono | `kern/ui/assets/fonts/` | SIL OFL 1.1 (`B612Mono-OFL.txt`) | (c) 2012 The B612 Project Authors |
| Barlow Condensed (as "Barlow Condensed TF": tabular figures frozen into the digits) | `kern/ui/assets/fonts/` | SIL OFL 1.1 (`BarlowCondensedTF-OFL.txt`) | (c) 2017 The Barlow Project Authors |
| Archivo, Public Sans (UI study only, not on the card) | `spikes/ui-look-2/graphic/fonts/` | SIL OFL 1.1 | (c) 2020 The Archivo Project Authors; (c) 2015 The Public Sans Project Authors |
| X11 misc-fixed 6x13 bold and 5x7 (OLED fonts) | `kern/surface/fonts/` | public domain | - |

Facts used without copying text or code: Force surface message numbers cross-checked against TheKikGen's
MPCLiveXplore-libs `tkgl_midimapper.h` (CC BY-NC 4.0), cited in `kern/surface/force_map.hpp`; the KICK's
rumble follows an idea from fm1-HYP1 (GPL-3), reimplemented.

## MIT licence (enaga-dsp, Plaits, stb_image_write)

The text below applies to each MIT part with its copyright line from the table above.

```
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## zlib licence (NanoVG, SDL3)

The text below applies to each zlib part with its copyright line from the table above.

```
This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```
