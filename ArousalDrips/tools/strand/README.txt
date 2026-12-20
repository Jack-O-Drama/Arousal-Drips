StrandLook (0.5.4): the drip strand as a see-through liquid.

- Materials/SFXDrip/Strand.bgsm is the wet layer's material (blend 6/7, alpha test,
  decal, two sided, template/OutfitTemplate_Wet.bgsm) with the strand textures.
  Opaque plus the checker cut-out showed as a grid; blended with the skin template
  it was not drawn at all.
- Textures: Strand_d is near white at about 51% alpha (0.5.5); Strand_s is full
  gloss. The plugin still sets smoothness and specular from Gloss and Shine.
- Meshes: Anatomy's Strand00-15 with an NiAlphaProperty added (flags 0x12ED,
  threshold 8), made with tools/strand/NifAlpha.cs (NiflySharp):
    dotnet run -- 12ED 8 Meshes/SFXDrip/Strand/*.nif
build.ps1 copies StrandLook over the assets made by make-assets.cjs.

Sparkle (0.5.4): Meshes/SFXDrip/Sparkle/Sparkle00-15.nif, one per strand because the
model cache hands back the same node for the same path. Three crossed quads, so one
always faces the camera, with an additive BSEffectShaderProperty (NiAlphaProperty 0x000D)
and Textures/SFXDrip/Sparkle_d.dds. Made with tools/sparkle (NiflySharp):
    dotnet run -- <any FO4 nif as version template> Sparkle.nif
