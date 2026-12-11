# Sharper artwork in Cursed Lands

Enable **Options → Display → Sharper artwork** and return to the Unreal main menu to prepare 2× copies of colour textures and interface art. The worker checks the texture, equipment and menu archives from the registered campaigns, including active texture overrides. The main menu shows progress and lets you cancel. Completed textures are reused if you return to the main menu on a later launch. On Windows the worker tries Vulkan inference first and retries with CPU inference using the same Real-ESRGAN model. Builds without the neural runtime use the engine's alpha-aware Lanczos filter on the CPU.

Prepared textures are stored in the profile's `Saved/SharperArt` directory. The cache keys include the source pixels, dimensions and wrap mode. A completed collection is reused until its inputs change or cache files are removed. During play, both raster rendering and path tracing load prepared pixels when present and use the authored artwork on a cache miss. The worker expands the original alpha channel to preserve cutout coverage, and UI source rectangles stay in authored coordinates. Terrain albedo is prepared by layer before packing and equipment is composited from prepared layers. A texture must fit the current renderer at 2×.

## Native Windows backend

The bridge adapts the Demiurges implementation of the `realesr-general-x4v3` network. The weights are from [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN/blob/master/docs/model_zoo.md), stored as half floats. The model runs at 4× and is area-resampled to 2×. The Windows DLL links the pinned [ncnn 20261020 static Windows SDK](https://github.com/Tencent/ncnn/releases/tag/20261020) and its bundled glslang. Their notices and the model licence are next to the DLL in `CursedLandsUE/Resources/ArtUpscale`. The DLL uses the Microsoft Visual C++ x64 runtime.

From the repo root, build with Visual Studio 2022 and CMake using the extracted x64 portion of `ncnn-20261020-windows-vs2022.zip`.

```powershell
cmake -S unreal/art_upscale -B build/art-upscale -A x64 "-DCMAKE_PREFIX_PATH=C:/SDK/ncnn-20261020-windows-vs2022/x64"
cmake --build build/art-upscale --config Release
Copy-Item build/art-upscale/Release/CursedLandsArtUpscale.dll unreal/CursedLandsUE/Resources/ArtUpscale/
```

Unreal stages the DLL, model and notices through the game module's runtime dependencies. Run `Automation RunTests CursedLands.Art.Upscale` in the Unreal automation runner to check cache generation, reuse and alpha coverage. To check CPU inference on Windows, rerun in a fresh process with `-EIArtUpscaleCPU`. A process that cannot render (`-nullrhi`) always infers on the CPU, so the Vulkan path is checked in a rendering run. `-EIArtUpscaleCache=<directory>` isolates test cache files, and `-LogCmds="LogTemp Verbose"` reports the backend used.
