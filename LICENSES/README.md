# Rendering and denoising licenses

## bgfx

ForgeCAD uses bgfx for the Metal and Vulkan viewports, path tracing and the
built-in GPU denoiser. The bgfx library is licensed under **BSD-2-Clause**.
If you distribute a ForgeCAD binary linked with bgfx, include the bgfx
copyright notice, license conditions and disclaimer in the materials
accompanying the binary. Preserve applicable notices for the SDK components
you redistribute, including those for bx, bimg and any bundled tools.
[bgfx license](https://github.com/bkaradzic/bgfx/blob/master/LICENSE) ·
[bx license](https://github.com/bkaradzic/bx/blob/master/LICENSE) ·
[bimg license](https://github.com/bkaradzic/bimg/blob/master/LICENSE).

## Open Image Denoise

ForgeCAD can use Intel® Open Image Denoise (OIDN) 2.x as an optional dependency
for the bgfx final render. OIDN is available under Apache-2.0, which is compatible
with GPLv3. [OIDN project](https://github.com/RenderKit/oidn) ·
[OIDN license text](OIDN-Apache-2.0.txt) ·
[Apache Software Foundation compatibility notes](https://www.apache.org/licenses/GPL-compatibility.html)

CMake locates OIDN through an installed SDK. For shared-library builds, the
standard installation relies on the separately installed OIDN runtime. The
`FORGECAD_ENABLE_OIDN` option can be set to `OFF` for builds that omit OIDN.

When redistributing OIDN components with a ForgeCAD binary, include the license
and the attribution and third-party notices for the exact OIDN package used.
Keep any notices for dependencies shipped in that package, including separate
notice files referenced by its third-party notice. Consult the corresponding
release when preparing the distribution. [OIDN releases](https://github.com/RenderKit/oidn/releases) ·
[OIDN 2.5.1 third-party notices](https://github.com/RenderKit/oidn/blob/v2.5.1/third-party-programs.txt)
