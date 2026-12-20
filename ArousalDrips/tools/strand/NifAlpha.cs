using NiflySharp;
using NiflySharp.Blocks;
// usage: NifAlpha <flags> <threshold> files...
ushort flags = Convert.ToUInt16(args[0], 16); byte thr = byte.Parse(args[1]);
foreach (var path in args.Skip(2)) {
  var nif = new NifFile(); nif.Load(path);
  foreach (var s in nif.GetShapes().ToList()) {
    if (s is BSTriShape tri) {
      var ap = new NiAlphaProperty(); ap.Flags = new NiflySharp.Bitfields.AlphaFlags(flags); ap.Threshold = thr;
      int idx = nif.AddBlock(ap);
      tri.AlphaPropertyRef = new NiBlockRef<NiAlphaProperty>(idx);
    }
  }
  nif.Save(path);
  var n2 = new NifFile(); n2.Load(path);
  var sh = n2.GetShapes().First() as BSTriShape;
  var a = n2.GetBlock<NiAlphaProperty>(sh!.AlphaPropertyRef);
  Console.WriteLine($"{Path.GetFileName(path)} valid {n2.Valid} alpha flags {a.Flags.Value:X} blend {a.Flags.AlphaBlend} test {a.Flags.AlphaTest} thr {a.Threshold} blocks {n2.Blocks.Count}");
}
