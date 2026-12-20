// Builds Meshes/SFXDrip/Sparkle.nif: three crossed quads (always one faces the camera) with an
// additive effect shader. Usage: Sparkle <template FO4 nif> <out nif>
using System.Numerics;
using NiflySharp; using NiflySharp.Blocks; using NiflySharp.Structs; using NiflySharp.Enums;
var tmpl = new NifFile(); tmpl.Load(args[0]);
var nif = new NifFile(); nif.Create(tmpl.Header.Version, true);
var root = nif.GetRootNode() ?? throw new Exception("no root");
root.Name = new NiStringRef("SparkleRoot");
var verts = new List<Vector3>(); var uvs = new List<TexCoord>(); var nrm = new List<Vector3>(); var tris = new List<Triangle>();
void Quad(Vector3 a, Vector3 b, Vector3 n) {
    ushort o = (ushort)verts.Count;
    verts.AddRange(new[]{ -a-b, a-b, a+b, -a+b });
    uvs.AddRange(new[]{ new TexCoord(0,1), new TexCoord(1,1), new TexCoord(1,0), new TexCoord(0,0) });
    for (int i=0;i<4;i++) nrm.Add(n);
    tris.Add(new Triangle(o,(ushort)(o+1),(ushort)(o+2))); tris.Add(new Triangle(o,(ushort)(o+2),(ushort)(o+3)));
}
Quad(new(0.5f,0,0), new(0,0.5f,0), new(0,0,1));
Quad(new(0.5f,0,0), new(0,0,0.5f), new(0,-1,0));
Quad(new(0,0.5f,0), new(0,0,0.5f), new(1,0,0));
var shape = new BSTriShape();
shape.Create(nif.Header.Version, verts, tris, uvs, nrm);
shape.Name = new NiStringRef("SparkleShape");
int shapeIdx = nif.AddBlock(shape);
root.Children.AddBlockRef(shapeIdx);
var fx = new BSEffectShaderProperty();
fx.ShaderFlags_F4SPF1 = Fallout4ShaderPropertyFlags1.ZBuffer_Test;
fx.ShaderFlags_F4SPF2 = Fallout4ShaderPropertyFlags2.Double_Sided | Fallout4ShaderPropertyFlags2.No_Fade;
fx.SourceTexture = new NiString4("Textures\\SFXDrip\\Sparkle_d.dds", true);
fx.UVScale = new TexCoord(1,1); fx.UVOffset = new TexCoord(0,0);
fx.TextureClampMode = 0; fx.LightingInfluence = 0;
fx.FalloffStartAngle = 1; fx.FalloffStopAngle = 1; fx.FalloffStartOpacity = 1; fx.FalloffStopOpacity = 1;
fx.BaseColor = new Color4(1,1,1,1); fx.BaseColorScale = 2.0f; fx.SoftFalloffDepth = 0; fx.EnvironmentMapScale = 1;
fx.GreyscaleTexture = new NiString4("", true); fx.EnvMapTexture = new NiString4("", true); fx.NormalTexture = new NiString4("", true); fx.EnvMaskTexture = new NiString4("", true);
fx.ReflectanceTexture = new NiString4("", true); fx.LightingTexture = new NiString4("", true); fx.EmitGradientTexture = new NiString4("", true);
fx.Name = new NiStringRef("");
shape.ShaderPropertyRef = new NiBlockRef<BSShaderProperty>(nif.AddBlock(fx));
var ap = new NiAlphaProperty(); ap.Flags = new NiflySharp.Bitfields.AlphaFlags(0x000D); ap.Threshold = 0; // SRC_ALPHA + ONE: adds light
shape.AlphaPropertyRef = new NiBlockRef<NiAlphaProperty>(nif.AddBlock(ap));
shape.IsSkinned = false;
Console.WriteLine("desc "+shape.VertexDesc);
nif.Save(args[1]);
var chk = new NifFile(); chk.Load(args[1]);
Console.WriteLine($"valid {chk.Valid} blocks {chk.Blocks.Count} " + string.Join(",", chk.Blocks.Select(b=>b.GetType().Name)));
foreach (var s in chk.GetShapes()) Console.WriteLine($"{s.Name} verts {s.VertexCount} skinned {s.IsSkinned}");
