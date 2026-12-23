# Arousal Drips

F4SE plugin for Fallout 4 (1.10.163, F4SE 0.6.23). The player character drips as her
Sex Attributes arousal rises: thin see-through strands form at the vaginal opening,
stretch under their own weight, break and fall. Light glints along the strand, a thinner
thread often comes along, strands collide with the thighs and calves (measured from the
body in game, LooksMenu morphs included), and no drips start while clothing covers the
opening.

What the mod does, its settings and requirements: [ArousalDrips/README.txt](ArousalDrips/README.txt).
Changelog (Portuguese): [ArousalDrips/LEIA-ME.txt](ArousalDrips/LEIA-ME.txt).

## Layout

- `ArousalDrips/Plugin.cpp`: the plugin (game side).
- `ArousalDrips/Drip.h`: strand physics (fixed 1/240 s steps).
- `ArousalDrips/BodyCollision.h`: reads a skinned body (file or game memory) and fits leg
  collision spheres; nearest-cloth test for the clothing check.
- `ArousalDrips/Wetness.h`: wet skin layer (off in 0.9.x; its meshes are not in this repository).
- `ArousalDrips/Papyrus/ArousalDrips.psc`: `GetDripState()`, drip state for other mods.
- `ArousalDrips/DripTest.cpp`: tests for the physics and the body reader, no game needed.
- `ArousalDrips/StrandLook/`: strand and sparkle meshes, material and textures.
- `ArousalDrips/tools/`: small NiflySharp tools that made the StrandLook meshes.

## Building

Needs Visual Studio (x64 tools), CMake 3.24+, Ninja, Node.js, 7-Zip, the Creation Kit (Papyrus
compiler and `Base.zip`) and the F4SE 0.6.23 source (`<Fallout 4>/src`). The packager also needs, in a `Corpos` folder next to
`ArousalDrips`, the Anatomy 1.2.9 archive (strand assets) and the fo4-ocbpc source zip for
commit 7d3978fc830d (licence text); or put the extracted assets in `Inputs/Anatomy`.

```
package-arousal-drips.cmd
```

It builds the DLL, runs the tests and writes `dist/ArousalDrips-0.9.1-beta-MO2.zip` and
`-Source.zip`. Edit the Visual Studio, Fallout 4 and Ninja paths in the .cmd for your machine.

The tests alone build anywhere: `g++ -std=c++20 -O2 ArousalDrips/DripTest.cpp && ./a.out`.

## Credits and licence

GPL-3.0 with the F4SE linking permission; see [LICENSE](LICENSE) and
[ArousalDrips/NOTICE.txt](ArousalDrips/NOTICE.txt). Strand path adapted from ReidenXerx's
fo4-ocbpc, solver based on LilRicefield's OStrands, strand assets from Anatomy by ReidenXerx.
