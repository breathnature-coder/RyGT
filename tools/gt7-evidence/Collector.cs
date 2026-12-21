// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-936: offline, bounded export of only the measured colour shader translations.
// No renderer DLL, game process, administrator permission, network or cache writes.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

internal static class Collector {
    internal static readonly ulong[] Programs = {
        0xbfa922ca, 0x0b1b18e3, 0x336b946e, 0x31f6e05d,
        0x53124176, 0x4ac3a84b, 0xaa11f7b2, 0x0989107a,
        0xe2352221, 0x7df429fc, 0x9a3b971c, 0xbd05ef1d,
        0xc6113ba0, 0x218c185a
    };
    const int MaxBlob = 4 * 1024 * 1024;
    const long Budget = 64L * 1024 * 1024;
    const int MaxIndex = 128 * 1024 * 1024;
    const uint IndexMagic = 0x31495052, RecordMagic = 0x314b5052;
    sealed class Rec {
        public uint File, Size;
        public ulong Offset, Check;
        public byte[] Header, Name;
    }
    sealed class Blob {
        public byte[] Data;
        public Rec Record;
    }
    static string Hex(ulong n) { return "0x" + n.ToString("x16", CultureInfo.InvariantCulture); }
    internal static string Spv(ulong h, int i) { return Hex(h) + "_" + i.ToString(CultureInfo.InvariantCulture) + ".spv"; }
    internal static string Meta(ulong h, int i) {
        // common/hash.h: HashCombine(u64,u64), not the 32-bit overload.
        return Hex(unchecked(h ^ ((ulong)i + 0x9e3779b9UL + (h << 12) + (h >> 4)))) + ".meta";
    }
    static bool Plain(string path) {
        return (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0;
    }
    static FileStream Open(string p) {
        if (!Plain(p)) throw new IOException("Reparse point refused");
        return new FileStream(p, FileMode.Open, FileAccess.Read, FileShare.Read);
    }
    static byte[] Bytes(BinaryReader r, int n) {
        var b = r.ReadBytes(n);
        if (b.Length != n) throw new EndOfStreamException();
        return b;
    }
    static string Sha(byte[] data) {
        using (var s = SHA256.Create()) return BitConverter.ToString(s.ComputeHash(data)).Replace("-", "").ToLowerInvariant();
    }
    static string ShaFile(string path) {
        using (var f = Open(path))
        using (var s = SHA256.Create()) return BitConverter.ToString(s.ComputeHash(f)).Replace("-", "").ToLowerInvariant();
    }
    static HashSet<string> Wanted() {
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        names.Add("store-version.txt");
        foreach (ulong h in Programs) for (int i = 0; i < 512; i++) {
            names.Add(Spv(h,i)); names.Add(Meta(h,i));
        }
        return names;
    }
    static Dictionary<string,Rec> ReadIndex(string folder, HashSet<string> wanted) {
        var selected = new Dictionary<string,Rec>(StringComparer.OrdinalIgnoreCase);
        string path = Path.Combine(folder,"pack.idx");
        if (!File.Exists(path)) {
            // Do not pretend a missing index is an empty packed store. No recovery writes.
            if (Directory.EnumerateFiles(folder,"pack-*.dat").Any())
                throw new InvalidDataException("Packed data has no index; no repair attempted");
            return selected;
        }
        using (var f = Open(path))
        using (var r = new BinaryReader(f)) {
            if (f.Length > MaxIndex) throw new InvalidDataException("Index exceeds read limit");
            while (f.Position < f.Length) {
                byte[] b = Bytes(r,48);
                int len = BitConverter.ToUInt16(b,6);
                if (BitConverter.ToUInt32(b,0) != IndexMagic || len < 1 || len > 1024 || b[4] > 2)
                    throw new InvalidDataException("Invalid pack index");
                byte[] nb = Bytes(r,len);
                string name = Encoding.ASCII.GetString(nb);
                if (!wanted.Contains(name)) continue;
                if (b[4] == 2) selected.Remove(name);
                else if (b[4] == 0) selected[name] = new Rec {
                    File = BitConverter.ToUInt32(b,8), Size = BitConverter.ToUInt32(b,12),
                    Offset = BitConverter.ToUInt64(b,16), Check = BitConverter.ToUInt64(b,32),
                    Header = b, Name = nb
                };
                // Touch updates only time, not the selected data record.
            }
        }
        return selected;
    }
    static Blob ReadBlob(string folder,string name,Dictionary<string,Rec> index) {
        Rec e;
        if (index.TryGetValue(name,out e)) {
            if (e.Size == 0 || e.Size > MaxBlob || e.File >= 100000 || e.Offset > long.MaxValue)
                throw new InvalidDataException("Blob bounds refused");
            string path = Path.Combine(folder,"pack-" + e.File.ToString("D3",CultureInfo.InvariantCulture) + ".dat");
            using (var f = Open(path))
            using (var r = new BinaryReader(f)) {
                long offset = (long)e.Offset;
                if (offset > f.Length || f.Length - offset < 20L + e.Name.Length + e.Size)
                    throw new InvalidDataException("Blob outside pack");
                f.Position = offset;
                byte[] hdr = Bytes(r,20);
                if (BitConverter.ToUInt32(hdr,0) != RecordMagic ||
                    BitConverter.ToUInt16(hdr,4) != e.Name.Length ||
                    BitConverter.ToUInt32(hdr,8) != e.Size ||
                    BitConverter.ToUInt64(hdr,12) != e.Check ||
                    !Bytes(r,e.Name.Length).SequenceEqual(e.Name))
                    throw new InvalidDataException("Pack header/index mismatch");
                return new Blob { Data=Bytes(r,(int)e.Size), Record=e };
            }
        }
        string loose = Path.Combine(folder,name);
        if (!File.Exists(loose)) return null;
        using (var f=Open(loose))
        using (var r=new BinaryReader(f)) {
            if (f.Length == 0 || f.Length > MaxBlob) throw new InvalidDataException("Loose blob bounds refused");
            return new Blob { Data=Bytes(r,(int)f.Length) };
        }
    }
    static void Write(ZipArchive zip,string path,byte[] data) {
        using (var s = zip.CreateEntry(path,CompressionLevel.Optimal).Open()) s.Write(data,0,data.Length);
    }
    static bool Add(ZipArchive zip,StreamWriter report,string folder,string label,string name,
                    Dictionary<string,Rec> index, ref long used) {
        Blob b;
        try { b=ReadBlob(folder,name,index); }
        catch (InvalidDataException) { report.WriteLine(label+"/"+name+"\tinvalid_record"); return false; }
        catch (IOException) { report.WriteLine(label+"/"+name+"\tread_error"); return false; }
        catch (UnauthorizedAccessException) { report.WriteLine(label+"/"+name+"\taccess_error"); return false; }
        if (b == null) return false;
        if (name.EndsWith(".spv",StringComparison.OrdinalIgnoreCase) &&
            (b.Data.Length<4 || (BitConverter.ToUInt32(b.Data,0)!=0x07230203 && BitConverter.ToUInt32(b.Data,0)!=0xfd2fb528))) {
            report.WriteLine(label+"/"+name+"\tbad_spirv_magic"); return false;
        }
        if (used + b.Data.Length > Budget) { report.WriteLine(label+"/"+name+"\tbudget_skipped"); return false; }
        used += b.Data.Length;
        Write(zip,label+"/"+name,b.Data);
        // Preserve the exact index entry for independent XXH3 validation in the analysis
        // environment. No entire index/pack is copied. For loose blobs only SHA256 is available.
        report.WriteLine(label+"/"+name+"\tok\t"+b.Data.Length+"\t"+Sha(b.Data)+"\t"+
            (b.Record==null ? "loose\t-" :
             "packed\t"+Convert.ToBase64String(b.Record.Header.Concat(b.Record.Name).ToArray())));
        return true;
    }
    internal static int Export(string root,string dest) {
        var wanted = Wanted();
        long used=0; int found=0;
        string cache=Path.Combine(root,"shaders-4ktv-h");
        if (!Directory.Exists(cache) || !Plain(cache)) throw new DirectoryNotFoundException("shaders-4ktv-h not found or redirected");
        using (var file = new FileStream(dest,FileMode.CreateNew,FileAccess.Write,FileShare.None))
        using (var zip = new ZipArchive(file,ZipArchiveMode.Create))
        using (var text = new MemoryStream()) {
            using (var report=new StreamWriter(text,new UTF8Encoding(false),1024,true)) {
                report.WriteLine("DIAG-GT7-936 | H cache, selected translated shaders only");
                string prx=Path.Combine(root,"libs","libSceVideoOut.prx");
                if (File.Exists(prx) && Plain(prx)) report.WriteLine("installed_renderer_sha256\t"+ShaFile(prx));
                report.WriteLine("relative_name\tstatus\tstored_bytes\tsha256\tsource\tindex_entry_base64");
                foreach (string folder in Directory.GetDirectories(cache).OrderBy(x=>x,StringComparer.OrdinalIgnoreCase)) {
                    string label=Path.GetFileName(folder);
                    if (!Regex.IsMatch(label,@"^CUSA24769(?:[-.][a-zA-Z0-9_.-]+)?$",RegexOptions.IgnoreCase)
                        || !Plain(folder) || (!File.Exists(Path.Combine(folder,"pack.idx")) &&
                        !Directory.EnumerateFiles(folder,"*.spv").Any() &&
                        !Directory.EnumerateFiles(folder,"pack-*.dat").Any())) continue;
                    Dictionary<string,Rec> index;
                    try { index=ReadIndex(folder,wanted); }
                    catch (InvalidDataException) { report.WriteLine(label+"\tinvalid_index"); continue; }
                    catch (IOException) { report.WriteLine(label+"\tindex_error"); continue; }
                    catch (UnauthorizedAccessException) { report.WriteLine(label+"\tindex_access_error"); continue; }
                    Add(zip,report,folder,label,"store-version.txt",index,ref used);
                    foreach (ulong h in Programs) {
                        int count=0;
                        for (int i=0;i<512;i++) {
                            if (Add(zip,report,folder,label,Spv(h,i),index,ref used)) {
                                count++; found++;
                                Add(zip,report,folder,label,Meta(h,i),index,ref used);
                            }
                        }
                        report.WriteLine(label+"/"+Hex(h)+"\tpermutations_collected\t"+count);
                    }
                }
                report.WriteLine("total_spv\t"+found);
                report.WriteLine("total_stored_bytes\t"+used);
            }
            Write(zip,"manifest.tsv",text.ToArray());
        }
        return found;
    }
    static int Main(string[] args) {
        try {
            if (Process.GetProcessesByName("Gran Turismo 7").Length>0 ||
                Process.GetProcessesByName("GT7").Length>0 ||
                Process.GetProcessesByName("RyGTLauncher").Length>0)
                throw new InvalidOperationException("Close GT7 and RyGTLauncher completely first.");
            string root=args.Length==1 ? Path.GetFullPath(args[0]) : AppDomain.CurrentDomain.BaseDirectory;
            Console.WriteLine("GT7 H offline shader evidence. Reads only the H cache; no game files modified.");
            if (!Directory.Exists(Path.Combine(root,"shaders-4ktv-h"))) {
                Console.WriteLine("Place this EXE next to RyGTLauncher.exe, or pass the game directory.");
                return 2;
            }
            string dest=Path.Combine(root,"GT7-H-shader-evidence-"+DateTime.Now.ToString("yyyyMMdd-HHmmss-fff")+".zip");
            int n=Export(root,dest);
            Console.WriteLine("Collected "+n+" SPIR-V variants. Output: "+Path.GetFileName(dest));
            Console.WriteLine(n>0 ? "Upload this ZIP for offline analysis." : "No matching shaders. Upload the small ZIP manifest for diagnosis.");
            return n>0 ? 0 : 3;
        } catch (Exception e) {
            Console.Error.WriteLine(e.Message); return 1;
        } finally {
            if (args.Length==0 && !Console.IsInputRedirected) { Console.WriteLine("Press Enter to close."); Console.ReadLine(); }
        }
    }
}
