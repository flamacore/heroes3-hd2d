# Third-party notices

| Component | Where | Licence |
|---|---|---|
| [Dear ImGui](https://github.com/ocornut/imgui) (Omar Cornut): the settings menu | `vendor/include/imgui` | MIT ([LICENSE.txt](vendor/include/imgui/LICENSE.txt)) |
| [GLEW](https://github.com/nigels-com/glew): OpenGL loading | `vendor/include/GL`, `vendor/lib/glew32s.lib` | Modified BSD, Mesa 3-D (MIT) and Khronos (MIT) ([LICENSE.txt](vendor/include/GL/LICENSE.txt)) |
| [stb_image, stb_image_write](https://github.com/nothings/stb) (Sean Barrett): screenshots | `vendor/include/stb` | MIT or public domain ([LICENSE.txt](vendor/include/stb/LICENSE.txt)) |
| [Anime4K](https://github.com/bloc97/Anime4K) (bloc97) and ScaleFX (Sp00kyFox), after their GLSL in HoMM3 HD+ mod (baratorch): art filters | `src/art_shaders.h`, `src/art.cpp` | MIT (text in `src/art_shaders.h`) |
| [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) (NGX): `h3rt.exe` links `nvsdk_ngx_s.lib` | not included; set `DLSS_SDK` to build | [NVIDIA RTX SDKs licence](https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt) |
| [AMD FSR SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK): `h3rt.exe` is built with its headers | not included; set `FSR_SDK` to build | MIT (headers) |

NVIDIA's runtime DLLs (`nvngx_dlss.dll`, `nvngx_dlssnr.dll`) and AMD's (`amd_fidelityfx_loader_dx12.dll`, `amd_fidelityfx_upscaler_dx12.dll`) are not part of this repository or its releases. If you ask it to, the
installer downloads `nvngx_dlss.dll` from NVIDIA's own repository and checks its SHA-256.

The layout of some of the game's structures was looked up in [H3API](https://github.com/RoseKavalier/H3API) (RoseKavalier, MIT).

Techniques the code follows, credited in the source where they are used: the FFT ocean (Tessendorf, *Simulating Ocean Water*, 2001),
stochastic tiling (Heitz & Neyret, *High-Performance By-Example Noise using a Histogram-Preserving Blending Operator*, 2018), scalable
ambient obscurance (McGuire et al., 2012), single-pass bokeh depth of field (Dennis Gustafsson) and contrast-adaptive sharpening.
