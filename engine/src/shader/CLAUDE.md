# Shaders

HLSL, Shader Model 6, for Direct3D 12, with entry points named per stage (`VSMain`, `PSMain`,
`CSTrace`).

`KukiShaderCompiler` (`engine/tools/compile_shaders.cpp`) compiles every entry point of every file
here while the engine is built, and writes the DXIL into a generated source the engine is built
with, where `FindCompiledShader("scene", "PSMain")` finds it. A shader that does not compile fails
the build with dxc's message. An entry point is any function at the start of a line named for its
stage, `VS`/`PS`/`CS` and a capital, so nothing lists them and nothing else may be named so. A file
that uses `RayQuery` is compiled for Shader Model 6.5, the rest for 6.0. Debug compiles without
optimisation and puts the debug information in PDBs beside the generated source in the build
tree, for PIX.

Constants shared with C++ come in as definitions from `SHADER_DEFINITIONS` (`shader_definitions.hpp`);
a shader not given one fails to compile rather than using a stale copy.

Shader files are `HEADER_FILE_ONLY` with `VS_TOOL_OVERRIDE "None"`, or MSBuild hands `.hlsl` to FXC
and the build fails.

`wind.hlsli` holds `Displace` (wind sway and waves), included by `scene.hlsl` and `shadow.hlsl`, so that
shadows and the prepass (and so the ink) move with the surface. A `.hlsli` is not compiled for itself;
a change to one compiles every shader again. Each shader that includes it declares `u_wind`, `u_gust`,
`u_air` and `u_waves` in its own constants.

`skin.hlsli` holds `SkinMatrix`, included by `scene.hlsl` and `shadow.hlsl` after each declares
`g_bones`: a skinned pool is one draw, and its bones buffer is every figure's after a count.

`SkyViewUV` (where a direction falls in the sky-view table) is kept word for word in
`atmosphere.hlsl` and `skybox.hlsl`: change both, or the background is drawn from the wrong
texels.
