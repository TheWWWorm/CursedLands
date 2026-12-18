# Third-party notices

Cursed Lands is licensed under the Apache License 2.0 ([LICENSE.md](LICENSE.md)). The components below keep their own licenses. Release packages carry the full texts in their `licenses/` folder.

## Unreal Engine

Cursed Lands is built with Unreal Engine 5.8 (Windows and Linux packages: NVIDIA's RTX branch of Unreal Engine 5.8; Android: Unreal Engine 5.8). Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States and elsewhere. Unreal® Engine, Copyright 1998–2026, Epic Games, Inc. All rights reserved. The engine is used under the Unreal Engine End User License Agreement; it is not covered by this project's license. Its third-party notices are distributed in `licenses/UnrealEngine/` of each package.

Portions of this software are copyright © The FreeType Project (https://www.freetype.org). All rights reserved.

## Bink movie decoder

`unreal/EIFormats/EIFormats_bink.cpp` and `EIFormats_bink.h` port the Bink container, video and audio decoders of FFmpeg (`libavformat/bink.c`, `libavcodec/bink.c`, `libavcodec/binkdsp.c`, `libavcodec/binkdata.h`, `libavcodec/binkaudio.c`; Konstantin Shishkov, Peter Ross and the FFmpeg developers). These two files are licensed under the [GNU Lesser General Public License 2.1](licenses/LGPL-2.1.txt) or later.

## LZMA decoder

The installer import's LZMA decoder follows Igor Pavlov's reference decoder (`LzmaSpec.cpp`, public domain), with LZMA2 framing as in XZ Utils (public domain / 0BSD).

## GOG installer reader

The GOG installer import reads Inno Setup installers following the file format as documented by the innoextract project. No innoextract code is included.

## InstallShield cabinet reader

The Lost in Astral disc import reads InstallShield cabinets using the Unshield format reference (https://github.com/twogood/unshield).

Copyright (c) 2003 David Eriksson <twogood@users.sourceforge.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## Lua

`unreal/ThirdParty/lua-5.1.5/` is Lua 5.1.5 (Copyright © 1994–2012 Lua.org, PUC-Rio; MIT license, see its `COPYRIGHT`), with execution-budget and recursion bounds added to its string library. It runs formula mods.

Mission scripts use [Lua 5.3.6](https://www.lua.org/ftp/) in `unreal/ThirdParty/lua-5.3.6/`, with execution limits in the string library. Mission binding names follow [EI-Rebuild](https://github.com/DoctorGester/ei-rebuild/tree/c3ea939bd808cd942564204e93573300daed00b6). Both MIT notices are included in [MISSION-LUA-LICENSE.txt](unreal/CursedLandsUE/Resources/Licenses/MISSION-LUA-LICENSE.txt).

## Grisu2

`unreal/EIFormats/thirdparty/grisu2/` holds the Grisu2 float formatting algorithm (Florian Loitsch; the simdjson authors) and a string-to-number routine from the Godot Engine (MIT), as pinned from Godot 4.7; see its `COPYRIGHT.txt`.

## Liberation fonts

The Liberation Sans, Serif and Mono fonts (Red Hat) in `unreal/CursedLandsUE/Assets/ArenaUI/fonts/` and `unreal/CursedLandsUE/Resources/WikiFonts/` are licensed under the SIL Open Font License 1.1; see the `LICENSE.txt` beside them.

## Texture upscaler

The optional texture upscaler (`unreal/art_upscale/`, shipped as `CursedLandsArtUpscale.dll`) uses Real-ESRGAN (BSD 3-Clause, Xintao Wang), ncnn (BSD 3-Clause, Tencent) and glslang (BSD 3-Clause and others, The Khronos Group). Their notices are in `unreal/CursedLandsUE/Resources/ArtUpscale/`.

## AMD FSR

The Windows package includes AMD's FSR 3 plugin for Unreal Engine and the AMD FidelityFX SDK runtime under AMD's MIT-style license; see `licenses/AMD/` of the package and `unreal/CursedLandsUE/Resources/Licenses/AMD-FSR-LICENSE.txt`. The plugin is not part of this repository; `unreal/tools/install_fsr_plugin.py` installs a local copy. AMD, the AMD Arrow logo, AMD FSR and combinations thereof are trademarks of Advanced Micro Devices, Inc.

## NVIDIA DLSS, Reflex and Streamline

The Windows package includes NVIDIA DLSS, NGX, Reflex and Streamline runtime components under the NVIDIA RTX SDKs license and the Streamline license; see `licenses/NVIDIA/` of the package. They are not covered by this project's license and are not part of this repository. NVIDIA, GeForce RTX and DLSS are trademarks and/or registered trademarks of NVIDIA Corporation in the U.S. and other countries.

## Original game content

Evil Islands: Curse of the Lost Soul («Проклятые земли») and Lost in Astral («Затерянные в Астрале»), their programs, texts, models, textures, animations, movies and audio are not licensed by this project. They remain the property of their respective rights holders. No game content is included in this repository or in its releases.
