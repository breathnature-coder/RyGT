// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-936: no game files in the tests.
using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
internal static class Checks {
    static void Assert(bool v) { if (!v) throw new Exception("Check failed"); }
    static void Entry(BinaryWriter index, byte op,string name,long offset,int size,ulong check) {
        var n=Encoding.ASCII.GetBytes(name);
        index.Write(0x31495052u); index.Write(op); index.Write((byte)0); index.Write((ushort)n.Length);
        index.Write(0u); index.Write((uint)size); index.Write((ulong)offset); index.Write(0L); index.Write(check);
        index.Write(0UL); index.Write(n);
    }
    static void Put(BinaryWriter d,BinaryWriter i,string name,byte[] bytes) {
        long p=d.BaseStream.Position; var n=Encoding.ASCII.GetBytes(name); const ulong check=42;
        d.Write(0x314b5052u); d.Write((ushort)n.Length);d.Write((ushort)0); d.Write((uint)bytes.Length);
        d.Write(check);d.Write(n);d.Write(bytes);Entry(i,0,name,p,bytes.Length,check);
    }
    static int Main() {
        string root=Path.Combine(Path.GetTempPath(),Guid.NewGuid().ToString("N"));
        string folder=Path.Combine(root,"shaders-4ktv-h","CUSA24769-direct-sets");
        Directory.CreateDirectory(folder);
        try {
            ulong h=Collector.Programs[0];
            string a=Collector.Spv(h,0), b=Collector.Spv(h,1), c=Collector.Spv(h,2), m=Collector.Meta(h,0);
            byte[] spv={3,2,35,7,0,0,0,0};
            byte[] packed={0x28,0xb5,0x2f,0xfd,1,2,3,4};
            File.WriteAllBytes(Path.Combine(folder,a),spv); // pack prevails
            File.WriteAllBytes(Path.Combine(folder,c),spv); // loose
            File.WriteAllBytes(Path.Combine(folder,"0x00000000deadbeef_0.spv"),spv); // unrelated
            File.WriteAllText(Path.Combine(folder,"savedata.txt"),"not selected");
            using (var d=new BinaryWriter(File.Create(Path.Combine(folder,"pack-000.dat"))))
            using (var i=new BinaryWriter(File.Create(Path.Combine(folder,"pack.idx")))) {
                Put(d,i,a,spv); Put(d,i,a,packed); Entry(i,1,a,0,0,0);
                Put(d,i,b,spv); Entry(i,2,b,0,0,0); Put(d,i,m,new byte[]{1,2,3});
                Put(d,i,"0x00000000deadbeef_0.spv",spv);
            }
            string result=Path.Combine(root,"out.zip");
            Assert(Collector.Export(root,result)==2);
            using (var f=File.OpenRead(result))
            using (var z=new ZipArchive(f,ZipArchiveMode.Read)) {
                string pre="CUSA24769-direct-sets/";
                Assert(z.Entries.Count==4 && z.GetEntry(pre+b)==null);
                Assert(z.GetEntry(pre+m)!=null && z.GetEntry(pre+c)!=null);
                using(var s=z.GetEntry(pre+a).Open()) { using(var o=new MemoryStream()) {s.CopyTo(o);Assert(o.ToArray().SequenceEqual(packed));} }
                using(var r=new StreamReader(z.GetEntry("manifest.tsv").Open())) Assert(r.ReadToEnd().Contains("total_spv\t2"));
            }
            // Torn index is reported, not repaired or used.
            using(var f=new FileStream(Path.Combine(folder,"pack.idx"),FileMode.Append)) f.WriteByte(1);
            long len=new FileInfo(Path.Combine(folder,"pack.idx")).Length;
            Assert(Collector.Export(root,Path.Combine(root,"torn.zip"))==0);
            Assert(new FileInfo(Path.Combine(folder,"pack.idx")).Length==len);
            Console.WriteLine("GT7 shader evidence checks passed.");
            return 0;
        } finally { Directory.Delete(root,true); }
    }
}
