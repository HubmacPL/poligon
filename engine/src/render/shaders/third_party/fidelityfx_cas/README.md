AMD FidelityFX CAS, contrast adaptive sharpening (https://github.com/GPUOpen-Effects/FidelityFX-CAS,
commit 9fabcc9a2c45f958aff55ddfda337e74ef894b7f), files `ffx_cas.h` and `ffx_a.h` from `ffx-cas`
and `LICENSE.txt`, taken as they are (MIT). The engine's shader that calls them is
`shaders/post/tonemap.frag.hlsl` (PostSettings::sharpen); the C++ side works out the constants as
`CasSetup` does (passes/output_pass.cpp).
