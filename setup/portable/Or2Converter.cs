using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

// OutRun 2 courses from the player's own copy of OutRun 2006: Coast 2 Coast (GitHub issue #10, docs/EXTRA-COURSES.md):
// the folder of the PC edition, or a disc image of the original Xbox edition. Both have the same stage folders; the
// Xbox models are turned into the PC edition's by Or2XboxModel.cs first. A port of the research converter (out/extra-courses-20261230/tools:
// pmt2smt.py, xenos.py, convert_all_or2.py), checked byte for byte against it with
// tools/compare_or2_import.py.
//
// C2C PC stage models are Sumo containers version 10 ("pmt": little-endian, DDS textures, index data in
// the system part); the XBLA game reads version 13 ("smt"): Xenos tiled textures (DXT swapped 8-in-16,
// ARGB 8-in-32) with 52-byte big-endian fetch headers, vertex data swapped 8-in-32 and index data
// swapped 8-in-16 after it, both in the video part. Everything else in a stage folder (collision,
// splines, fog/sun, OSO) is copied as it is: the XBLA game reads the same files.
//
// Written for the .NET Framework compiler (C# 5): no newer syntax.
namespace Outrun.Setup {
    internal sealed class Or2FileError {
        internal string Path, Message;
        public override string ToString(){return Path+": "+Message;}
    }
    internal sealed class Or2ConvertResult {
        internal readonly List<string> Written=new List<string>();   // relative to the output folder, '/' separated
        internal readonly List<Or2FileError> Errors=new List<Or2FileError>();
        // Sets the copy doesn't have whole (the courses in reverse): nothing of them is in Written. ReverseProblem says so to the player.
        internal readonly List<ExtraSet> Without=new List<ExtraSet>();
        internal string ReverseProblem;
    }

    // One set of extra courses in resources\extra: its stage folders (Stage\<code>), its course file (Scripts\..., for
    // sets the game has no course for) and the manifest that lists their files. Adding or removing one set leaves the
    // others. OutRun 2, and the 30 stages in reverse with it, come from Coast 2 Coast (PC folder or Xbox disc image); Scud Race and
    // Daytona, always added together, from an OutRun 2 disc image (Or2XboxCourses.cs).
    internal sealed class ExtraSet {
        internal readonly string ManifestName,ManifestHeader,Script;
        internal readonly string[] Codes;
        ExtraSet(string manifestName,string manifestHeader,string script,params string[] codes){ManifestName=manifestName;ManifestHeader=manifestHeader;Script=script;Codes=codes;}
        // The 15 OutRun 2 stages (C2C Stage\<code>), in stage id order 0-14.
        internal static readonly ExtraSet OutRun2=new ExtraSet("or2-manifest.txt","OutRun2 C2C import v1",null,
            "PALM","LAKE","INDU","ALPI","SNOW","CLOU","CAST","GHOS","FORE","DESE","TULI","METR","RUIN","CAPE","IMPE");
        // The same and the game's own 15 stages (ids 15-29) in reverse (ids 30-44 and 45-59): folders of their own, which the game has no
        // files of. A copy without them still has the others.
        internal static readonly ExtraSet OutRun2Reverse=new ExtraSet("or2-reverse-manifest.txt","OutRun2 C2C reverse import v1",null,OutRun2.Codes.Select(c=>c+"_R").ToArray());
        internal static readonly ExtraSet OriginalReverse=new ExtraSet("original-reverse-manifest.txt","OutRun Online C2C reverse import v1",null,
            "BEAC_R","SEQU_R","NIAG_R","LASV_R","ALAS_R","GRAN_R","SANF_R","AMAZ_R","MACH_R","YOSE_R","MAYA_R","NEWY_R","PRIN_R","FLOR_R","EAST_R");
        // In the order they are driven (src/extra_routes.cpp).
        internal static readonly ExtraSet ScudRace=new ExtraSet("scud-manifest.txt","OutRun2 Xbox Scud Race v1","Scripts/csc_data_scud.bin","6A","6B","6C","6D");
        internal static readonly ExtraSet Daytona=new ExtraSet("daytona-manifest.txt","OutRun2 Xbox Daytona v1","Scripts/csc_data_daytona.bin","7B","7C","7A");
        internal static readonly Regex FileName=new Regex(@"^[A-Za-z0-9_]+\.sz\z",RegexOptions.IgnoreCase);

        // What the set has below resources\extra: its stage folders and course file, then its manifest.
        internal IEnumerable<string> Parts {get{return Codes.Select(c=>"Stage/"+c).Concat(Script==null?new string[0]:new[]{Script}).Concat(new[]{ManifestName});}}
        // "Stage/<one of the codes>/<file>" and the course file: the only paths a manifest may list.
        bool Owns(string path){var p=path.Split('/');return path==Script||p.Length==3&&p[0]=="Stage"&&Codes.Contains(p[1])&&FileName.IsMatch(p[2]);}

        // resources\extra\<ManifestName>: the header line, then per file "<path>\t<bytes>\t<sha256>" (path
        // relative to the extra folder, '/' separated; lower-case hex). src/extra_courses.cpp reads it.
        // Lists those of `files` that are the set's.
        internal void WriteManifest(string extra,IEnumerable<string> files) {
            var text=new StringBuilder();text.Append(ManifestHeader).Append('\n');
            using(var sha=SHA256.Create()) {
                foreach(string rel in files.Where(Owns).OrderBy(p=>p,StringComparer.Ordinal)) {
                    string path=Path.Combine(extra,rel.Replace('/',Path.DirectorySeparatorChar));
                    byte[] hash;using(var f=File.OpenRead(path))hash=sha.ComputeHash(f);
                    text.Append(rel).Append('\t').Append(new FileInfo(path).Length).Append('\t').Append(BitConverter.ToString(hash).Replace("-","").ToLowerInvariant()).Append('\n');
                }
            }
            File.WriteAllText(Path.Combine(extra,ManifestName),text.ToString(),new UTF8Encoding(false));
        }

        // How many files the manifest lists when every stage is in it and every file is there (by size), else -1.
        // No hashing: the setup screen calls this when it opens.
        internal int CheckInstalled(string extra) {
            try {
                string manifest=Path.Combine(extra,ManifestName);if(!File.Exists(manifest))return -1;
                var lines=File.ReadAllLines(manifest,Encoding.UTF8);
                if(lines.Length<2||lines[0].TrimEnd()!=ManifestHeader)return -1;
                int count=0;bool script=Script==null;var stages=new HashSet<string>();
                for(int i=1;i<lines.Length;i++) {
                    if(lines[i].Length==0)continue;
                    var parts=lines[i].Split('\t');long bytes;
                    if(parts.Length!=3||!Owns(parts[0])||!Int64.TryParse(parts[1],out bytes))return -1;
                    string path=Path.Combine(extra,parts[0].Replace('/',Path.DirectorySeparatorChar));
                    if(!File.Exists(path)||new FileInfo(path).Length!=bytes)return -1;
                    if(parts[0]==Script)script=true;else stages.Add(parts[0].Split('/')[1]);
                    count++;
                }
                return stages.Count==Codes.Length&&script?count:-1;
            }catch(IOException){return -1;}catch(UnauthorizedAccessException){return -1;}
        }
    }

    internal static class Or2Courses {
        // The files every one of the 15 stage folders has, on the PC and on the Xbox ('#' = the stage's code). A folder without one
        // of these is not a complete copy. (Stages have one to four more, which the game never opens: backgrounds, a
        // second spline.)
        static readonly string[] StageFiles={"cs_CS_#_pmt.sz","cs_CS_#_bin.sz","cs_ENV_#_pmt.sz","cs_ENV_#_bin.sz","coli_CS_#_bin.sz","maya_spl_#_bin.sz",
            "obj_course_obj_cs_#_pmt.sz","obj_course_obj_sky_#_pmt.sz","oso_cs_#.sz","oso_dyn_cs_#_bin.sz","scn_env_fog_#_bin.sz","scn_env_sun_#_bin.sz"};
        // The files the game opens for a stage in reverse, as its stage table spells them ('#' = PALM_R, '~' = palm_r; the two copies
        // differ in upper and lower case). The sky is the normal stage's. Its folder has one to six more that are never opened.
        static readonly string[] ReverseFiles={"cs_CS_#_pmt.sz","cs_CS_#_bin.sz","cs_ENV_#_pmt.sz","cs_ENV_#_bin.sz","coli_CS_#_bin.sz","maya_spl_#_bin.sz",
            "obj_course_obj_cs_~_pmt.sz","oso_cs_~.sz","scn_env_fog_#_bin.sz","scn_env_sun_#_bin.sz"};
        const string ReverseMoving="oso_dyn_cs_~_bin.sz";  // (the OutRun 2 stages' only)
        static readonly ExtraSet[] ReverseSets={ExtraSet.OutRun2Reverse,ExtraSet.OriginalReverse};
        internal static IEnumerable<string> ReverseNames(ExtraSet set) {
            var files=set==ExtraSet.OutRun2Reverse?ReverseFiles.Concat(new[]{ReverseMoving}):ReverseFiles;
            return set.Codes.SelectMany(c=>files.Select(n=>"Stage/"+c+"/"+n.Replace("#",c).Replace("~",c.ToLowerInvariant())));
        }
        // What to tell the player about a copy without `sets` of the two in reverse; null: it has both. `missing`: the first file that is
        // missing or damaged.
        static string WithoutReverse(int sets,bool damaged,string missing) {
            return sets==0?null:sets==ReverseSets.Length&&!damaged?ExtraTexts.Say("This copy doesn't have the courses in reverse."):
                ExtraTexts.Say("This copy doesn't have all courses in reverse. Missing or damaged: {0}.",missing.Replace('/','\\'));
        }
        // How many of the two sets in reverse a copy (CheckSource passed) has whole, by the files' names, and what to tell the player
        // when it isn't both.
        internal static int ReverseIn(string source,out string problem) {
            int without=0;string first=null;
            Action<Func<string,bool>> look=has=>{
                without=0;first=null;
                foreach(var set in ReverseSets){string missing=ReverseNames(set).FirstOrDefault(n=>!has(n));if(missing!=null){without++;first=first??missing;}}
            };
            if(!File.Exists(source))look(n=>File.Exists(Path.Combine(source,n)));
            else try{using(var image=new XboxImage(source,true))look(n=>image.Has(n)&&image.Whole(n));}catch(IOException){look(n=>false);}catch(InvalidDataException){look(n=>false);}
            problem=WithoutReverse(without,false,first);return ReverseSets.Length-without;
        }
        // What a copy's courses take in this game's folder, in MB. `reverse`: the sets in reverse it has.
        internal static int SizeMb(int reverse){return 65*(reverse+1)-reverse/2*5;}

        // Null when `source` is a C2C PC folder or Xbox disc image with every file this needs, else why not (for the
        // status line). Only the files' names count: other editions of the game may have other contents.
        internal static string CheckSource(string source) {
            if(!File.Exists(source))return CheckFolder(source);
            try {
                using(var image=new XboxImage(source,true)) {
                    var missing=ExtraSet.OutRun2.Codes.SelectMany(c=>StageFiles.Select(n=>"Stage/"+c+"/"+n.Replace("#",c))).Where(n=>!image.Has(n)).ToList();
                    if(missing.Count>0)return Missing("This disc image doesn't have all OutRun 2 courses.",missing.Select(n=>n.Replace('/','\\')).ToList());
                    return image.Names.Where(Needed).All(image.Whole)?null:ExtraTexts.Say(XboxImage.CutOff);
                }
            }catch(InvalidDataException ex){return ex.Message;}
            catch(IOException ex){return ExtraTexts.Say("This file can't be read. {0}",ex.Message);}
            catch(UnauthorizedAccessException ex){return ExtraTexts.Say("This file can't be read. {0}",ex.Message);}
        }
        // Whether a file of the disc ("Stage/PALM/<name>") is one of those the game opens.
        static bool Needed(string path) {
            string[] p=path.Split('/');
            return p.Length==3&&ExtraSet.OutRun2.Codes.Contains(p[1])&&StageFiles.Any(n=>String.Equals(n.Replace("#",p[1]),p[2],StringComparison.OrdinalIgnoreCase));
        }
        static string CheckFolder(string root) {
            if(String.IsNullOrEmpty(root)||!Directory.Exists(root))return ExtraTexts.Say("This folder can't be found.");
            // (An unpacked Xbox disc has the PC version's folders and names, but models of its own kind.)
            if(File.Exists(Path.Combine(root,"default.xbe")))return ExtraTexts.Say("This folder was unpacked from an Xbox disc. Choose the disc image itself (the .iso file), or the folder of the PC version.");
            if(File.Exists(Path.Combine(root,"SYSTEM.CNF"))||Directory.Exists(Path.Combine(root,"PSP_GAME")))return ExtraTexts.Say(XboxImage.PlayStationC2c);
            var codes=ExtraSet.OutRun2.Codes;
            if(!Directory.Exists(Path.Combine(root,"Scripts","bin"))||!codes.Any(c=>Directory.Exists(Path.Combine(root,"Stage",c))))
                return ExtraTexts.Say("This isn't an OutRun 2006: Coast 2 Coast PC folder. Choose the folder that has Stage and Scripts in it.");
            var missing=codes.SelectMany(c=>StageFiles.Select(n=>Path.Combine("Stage",c,n.Replace("#",c)))).Where(p=>!File.Exists(Path.Combine(root,p))).ToList();
            if(missing.Count==0)return null;
            return Missing("This isn't a complete PC copy of Coast 2 Coast.",missing);
        }
        // `problem` with the first file that is missing, and how many more are.
        internal static string Missing(string problem,List<string> files) {
            return files.Count==1?ExtraTexts.Say(problem+" Missing: {0}.",files[0]):ExtraTexts.Say(problem+" Missing: {0} and {1} more.",files[0],files.Count-1);
        }

        // For the launcher: whether `root` has Coast 2 Coast's course folders, from the PC or unpacked from the Xbox disc.
        internal static bool IsFolder(string root){return Directory.Exists(Path.Combine(root,"Scripts","bin"))&&ExtraSet.OutRun2.Codes.Any(c=>Directory.Exists(Path.Combine(root,"Stage",c)));}

        // One file to convert: where it goes ("Stage/<code>/<file>", a model still with its old ending), and how to read it.
        sealed class Job{internal string Target;internal ExtraSet Set;internal Func<byte[]> Read;}

        // Converts the 15 stage folders of a C2C copy (CheckSource passed) into output\Stage\<code>, and the stages in reverse it has
        // into output\Stage\<code>_R. Reads `source`, writes only below `output`. A file that is damaged or not understood is an error
        // in the result, in reverse it only leaves out its set; cancelling, and a disk or access error, throws.
        internal static Or2ConvertResult Convert(string source,string output,Action<int,string> report,CancellationToken cancel) {
            var jobs=new List<Job>();
            if(File.Exists(source))using(var image=new XboxImage(source,true)) {
                foreach(string name in image.Names.Where(Needed).OrderBy(n=>Array.IndexOf(ExtraSet.OutRun2.Codes,n.Split('/')[1])).ThenBy(n=>n,StringComparer.OrdinalIgnoreCase)){string file=name;jobs.Add(new Job{Target=file,Set=ExtraSet.OutRun2,Read=()=>image.Read(file)});}
                int[] nodes;return Convert(jobs,name=>image.Has(name)&&image.Whole(name)?(Func<byte[]>)(()=>image.Read(name)):null,plain=>Or2XboxModel.Convert(plain,out nodes),output,report,cancel);
            }
            foreach(string code in ExtraSet.OutRun2.Codes) {
                foreach(string file in Directory.GetFiles(Path.Combine(source,"Stage",code)).OrderBy(p=>p,StringComparer.OrdinalIgnoreCase)) {
                    string name=Path.GetFileName(file);
                    if(!ExtraSet.FileName.IsMatch(name))continue;  // (not a game file: desktop.ini, a backup copy)
                    string from=file;jobs.Add(new Job{Target="Stage/"+code+"/"+name,Set=ExtraSet.OutRun2,Read=()=>File.ReadAllBytes(from)});
                }
            }
            return Convert(jobs,name=>{string from=Path.Combine(source,name.Replace('/',Path.DirectorySeparatorChar));return File.Exists(from)?(Func<byte[]>)(()=>File.ReadAllBytes(from)):null;},plain=>Or2Model.Convert(plain),output,report,cancel);
        }
        // `find`: how to read a file of the copy, null when it hasn't got it.
        static Or2ConvertResult Convert(List<Job> jobs,Func<string,Func<byte[]>> find,Func<byte[],byte[]> model,string output,Action<int,string> report,CancellationToken cancel) {
            var result=new Or2ConvertResult();string missing=null;bool damaged=false;
            Action<ExtraSet,string> without=(set,file)=>{if(!result.Without.Contains(set))result.Without.Add(set);missing=missing??file;};
            foreach(var set in ReverseSets) {
                var more=ReverseNames(set).Select(n=>new Job{Target=n,Set=set,Read=find(n)}).ToList();var gone=more.FirstOrDefault(j=>j.Read==null);
                if(gone!=null)without(set,gone.Target);else jobs.AddRange(more);
            }
            for(int i=0;i<jobs.Count;i++) {
                cancel.ThrowIfCancellationRequested();
                var job=jobs[i];string rel=job.Target;bool isModel=rel.EndsWith("_pmt.sz",StringComparison.OrdinalIgnoreCase),reading=true;
                if(result.Without.Contains(job.Set))continue;  // (one of its files was damaged)
                if(isModel)rel=rel.Substring(0,rel.Length-7)+"_smt.sz";
                if(report!=null)report(i*100/jobs.Count,rel);
                try {
                    // (Unpacked even when copied as it is: a damaged file is found here, not in a race.)
                    byte[] data=job.Read(),plain=Zlib.Decompress(data);reading=false;
                    if(isModel)data=Zlib.Compress(model(plain));
                    string target=Path.Combine(output,rel.Replace('/',Path.DirectorySeparatorChar));
                    Directory.CreateDirectory(Path.GetDirectoryName(target));
                    File.WriteAllBytes(target,data);
                    result.Written.Add(rel);
                }catch(Exception ex){
                    bool extra=job.Set!=ExtraSet.OutRun2;
                    if((ex is IOException||ex is UnauthorizedAccessException)&&!(extra&&reading))throw;
                    if(extra){without(job.Set,job.Target);damaged=true;}else result.Errors.Add(new Or2FileError{Path=rel,Message=ex.GetType().Name+": "+ex.Message});
                }
            }
            foreach(var set in result.Without) {
                result.Written.RemoveAll(f=>set.Codes.Contains(f.Split('/')[1]));
                foreach(string code in set.Codes){string folder=Path.Combine(output,"Stage",code);if(Directory.Exists(folder))Directory.Delete(folder,true);}
            }
            result.ReverseProblem=WithoutReverse(result.Without.Count,damaged,missing);
            if(report!=null)report(100,"done");
            return result;
        }
    }

    // zlib streams (RFC 1950) over the framework's raw DeflateStream: every .sz file of a stage folder is one
    // (78 DA), in C2C and in the XBLA game.
    internal static class Zlib {
        // The files of the original Xbox game: zlib too, or gzip behind the text "or2 <size> ".
        internal static byte[] Unpack(byte[] data) {
            int start=0;if(data.Length>4&&data[0]=='o'&&data[1]=='r'&&data[2]=='2'&&data[3]==' ')while(start<64&&start+1<data.Length&&!(data[start]==0x1F&&data[start+1]==0x8B))start++;
            if(start+18>data.Length||data[start]!=0x1F||data[start+1]!=0x8B)return Decompress(data);
            using(var input=new GZipStream(new MemoryStream(data,start,data.Length-start),CompressionMode.Decompress))using(var output=new MemoryStream()) {
                input.CopyTo(output);
                // (It checks the checksum, but just stops early on a file that was cut off: the size ends the file.)
                if((uint)output.Length!=BitConverter.ToUInt32(data,data.Length-4))throw new InvalidDataException("the file is damaged (size)");
                return output.ToArray();
            }
        }
        internal static byte[] Decompress(byte[] data) {
            if(data.Length<6||(data[0]&0x0F)!=8||((data[0]<<8)|data[1])%31!=0||(data[1]&0x20)!=0)throw new InvalidDataException("not a zlib file");
            byte[] result;
            using(var input=new DeflateStream(new MemoryStream(data,2,data.Length-2),CompressionMode.Decompress))using(var output=new MemoryStream()){input.CopyTo(output);result=output.ToArray();}
            // The checksum ends the file. (DeflateStream just stops early on a file that was cut off.)
            int end=data.Length-4;
            if(Adler(result)!=(((uint)data[end]<<24)|((uint)data[end+1]<<16)|((uint)data[end+2]<<8)|data[end+3]))throw new InvalidDataException("the file is damaged (checksum)");
            return result;
        }
        internal static byte[] Compress(byte[] data) {
            using(var output=new MemoryStream()) {
                output.WriteByte(0x78);output.WriteByte(0xDA);
                using(var deflate=new DeflateStream(output,CompressionLevel.Optimal,true))deflate.Write(data,0,data.Length);
                uint adler=Adler(data);
                output.WriteByte((byte)(adler>>24));output.WriteByte((byte)(adler>>16));output.WriteByte((byte)(adler>>8));output.WriteByte((byte)adler);
                return output.ToArray();
            }
        }
        static uint Adler(byte[] data) {
            uint a=1,b=0;
            for(int i=0;i<data.Length;) {
                int n=Math.Min(5552,data.Length-i);
                for(int k=0;k<n;k++,i++){a+=data[i];b+=a;}
                a%=65521;b%=65521;
            }
            return (b<<16)|a;
        }
    }

    // pmt (v10, C2C PC) -> smt (v13, XBLA) model container: pmt2smt.py + xenos.py.
    internal static class Or2Model {
        static uint U32(byte[] b,int o){return BitConverter.ToUInt32(b,o);}
        static void Put32(byte[] b,int o,long v){if(v<0||v>UInt32.MaxValue)throw new InvalidDataException("offset out of range");uint u=(uint)v;b[o]=(byte)u;b[o+1]=(byte)(u>>8);b[o+2]=(byte)(u>>16);b[o+3]=(byte)(u>>24);}
        static int At(long v,byte[] p){if(v<0||v>p.Length)throw new InvalidDataException("offset outside the file");return (int)v;}
        static byte[] Slice(byte[] p,long start,long end){
            if(start<0||end>p.Length||end<start)throw new InvalidDataException("data outside the file");
            var r=new byte[end-start];Buffer.BlockCopy(p,(int)start,r,0,r.Length);return r;
        }
        static byte[] Swap16(byte[] b){if(b.Length%2!=0)throw new InvalidDataException("odd 16-bit data length");var a=new byte[b.Length];for(int i=0;i<b.Length;i+=2){a[i]=b[i+1];a[i+1]=b[i];}return a;}
        static byte[] Swap32(byte[] b){if(b.Length%4!=0)throw new InvalidDataException("32-bit data length not a multiple of 4");var a=new byte[b.Length];for(int i=0;i<b.Length;i+=4){a[i]=b[i+3];a[i+1]=b[i+2];a[i+2]=b[i+1];a[i+3]=b[i];}return a;}

        // ---- xenos.py
        static long Al(long v,long n){return (v+n-1)/n*n;}
        static int Log2c(long v){int r=0;while((1L<<r)<v)r++;return r;}
        static long TiledOuter(long y,long width,int lb) {
            long macro=((y>>5)*(width>>5))<<(lb+7);
            long micro=((y&6)<<2)<<lb;
            return macro+((micro&~0xFL)<<1)+(micro&0xF)+((y&8)<<(3+lb))+((y&1)<<4);
        }
        static long TiledInner(long x,long y,int lb,long b) {
            long macro=(x>>5)<<(lb+7);
            long micro=(x&7)<<lb;
            long offset=b+(macro+((micro&~0xFL)<<1)+(micro&0xF));
            return ((offset&~0x1FFL)<<3)+((offset&0x1C0)<<2)+(offset&0x3F)+((y&16)<<7)+(((((y&8)>>2)+(x>>3))&3)<<6);
        }
        static long Tiled(long x,long y,long pitch,int lb){return TiledInner(x,y,lb,TiledOuter(y,pitch,lb));}
        // Texel offset of a mip level inside the packed tail.
        static void PackedOffset(int w,int h,int mip,out int ox,out int oy) {
            int lw=Log2c(w),lh=Log2c(h),ls=Math.Min(lw,lh);
            if(ls>4+mip)throw new InvalidDataException("mip level not in the packed tail");
            int b=ls>4?ls-4:0,pm=mip-b;
            if(pm<3){if(lw>lh){ox=0;oy=16>>pm;}else{ox=16>>pm;oy=0;}return;}
            if(lw>lh){ox=(1<<(lw-b))>>(pm-2);oy=0;return;}
            ox=0;oy=(1<<(lh-b))>>(pm-2);
        }
        struct Level{public int L;public long RegionOffset,Pitch,Ox,Oy;}
        static int PackedStart(int w,int h,int mips){for(int l=0;l<mips;l++)if(Math.Min(Math.Max(1,w>>l),Math.Max(1,h>>l))<=16)return l;return mips;}
        static List<Level> TextureLayout(int w,int h,int mips,int bs,int bd,out long total,out long basesize) {
            long bw=Math.Max(1,(w+bd-1)/bd),bh=Math.Max(1,(h+bd-1)/bd);
            var lv=new List<Level>();int ps=PackedStart(w,h,mips);int ox,oy;
            if(ps==0) {
                long pitch=Al(bw,32),size=pitch*Al(bh,32)*bs;
                for(int l=0;l<mips;l++){PackedOffset(w,h,l,out ox,out oy);if(mips==1)ox=oy=0;/* one level: the header has no packed-tail bit, so it is read at 0 */lv.Add(new Level{L=l,RegionOffset=0,Pitch=pitch,Ox=ox/bd,Oy=oy/bd});}
                total=Al(size,4096);basesize=0;return lv;
            }
            basesize=Al(Al(bw,32)*Al(bh,32)*bs,4096);
            lv.Add(new Level{L=0,RegionOffset=0,Pitch=Al(bw,32),Ox=0,Oy=0});
            long cur=basesize;
            for(int l=1;l<mips;l++) {
                int lw=Math.Max(1,w>>l),lh=Math.Max(1,h>>l);long lbw=Math.Max(1,(lw+bd-1)/bd),lbh=Math.Max(1,(lh+bd-1)/bd);
                if(l<ps){long pitch=Al(lbw,32);lv.Add(new Level{L=l,RegionOffset=cur,Pitch=pitch,Ox=0,Oy=0});cur+=Al(pitch*Al(lbh,32)*bs,4096);}
                else {
                    long tw=Math.Max(1,((w>>ps)+bd-1)/bd);long pitch=Al(tw,32);
                    PackedOffset(w,h,l,out ox,out oy);lv.Add(new Level{L=l,RegionOffset=cur,Pitch=pitch,Ox=ox/bd,Oy=oy/bd});
                }
            }
            if(ps<mips){long tw=Math.Max(1,((w>>ps)+bd-1)/bd),th=Math.Max(1,((h>>ps)+bd-1)/bd);cur+=Al(Al(tw,32)*Al(th,32)*bs,4096);}
            total=cur;return lv;
        }

        // ---- pmt2smt.py
        // format -> (bytes per block, texels per block side, Xenos format)
        static bool Format(int f,out int bs,out int bd,out uint xf) {
            switch(f){
                case 0x0C:bs=8;bd=4;xf=0x52;return true;   // DXT1
                case 0x0E:bs=16;bd=4;xf=0x53;return true;  // DXT3
                case 0x0F:bs=16;bd=4;xf=0x54;return true;  // DXT5
                case 0x06:case 0x07:bs=4;bd=1;xf=0x86;return true;  // ARGB / XRGB
            }
            bs=bd=0;xf=0;return false;
        }
        sealed class Texture{public int Rec;public uint Off,Fmt;}
        sealed class Mesh{public uint Ip,IbBytes;public uint[] Vps;}

        static void TexInfo(uint fw,out int f,out int mips,out int w,out int h,out bool cube) {
            f=(int)((fw>>8)&0xFF);mips=Math.Max(1,(int)((fw>>16)&0xF));
            w=1<<(int)((fw>>20)&0xF);h=1<<(int)((fw>>24)&0xF);cube=(fw&4)!=0;
        }

        // src: file offset of the PC texture. Returns the tiled data; slot = its room in the video part.
        static byte[] ConvertTexture(byte[] p,long src,uint fw,bool compactCubes,out long slot,out byte[] header,out long used) {
            int f,mips,w,h;bool cube;TexInfo(fw,out f,out mips,out w,out h,out cube);
            int bs,bd;uint xf;if(!Format(f,out bs,out bd,out xf))throw new InvalidDataException("unknown texture format 0x"+f.ToString("X2"));
            int lb=bs==4?2:bs==8?3:4;
            // Stage files carry a 128-byte DDS header per texture; BK objects store raw blocks.
            long data=src+4<=p.Length&&p[src]==(byte)'D'&&p[src+1]==(byte)'D'&&p[src+2]==(byte)'S'&&p[src+3]==(byte)' '?src+128:src;
            long total,basesize;var lv=TextureLayout(w,h,mips,bs,bd,out total,out basesize);
            int faces=cube?6:1;
            long size=total*faces;if(size>int.MaxValue)throw new InvalidDataException("texture too large");
            var output=new byte[size];long o=data;
            for(int face=0;face<faces;face++) {
                long fb=face*total;
                foreach(var level in lv) {
                    int lw=Math.Max(1,w>>level.L),lh=Math.Max(1,h>>level.L);
                    int lbw=Math.Max(1,(lw+bd-1)/bd),lbh=Math.Max(1,(lh+bd-1)/bd);
                    long row=(long)lbw*bs;
                    for(int by=0;by<lbh;by++) {
                        byte[] line=Slice(p,o+by*row,o+(by+1)*row);
                        line=bd==4?Swap16(line):Swap32(line);
                        for(int bx=0;bx<lbw;bx++) {
                            long t=fb+level.RegionOffset+Tiled(bx+level.Ox,by+level.Oy,level.Pitch,lb);
                            if(t<0||t+bs>output.Length)throw new InvalidDataException("texture block outside its layout");
                            Buffer.BlockCopy(line,bx*bs,output,(int)t,bs);
                        }
                    }
                    o+=(long)lbw*lbh*bs;
                }
            }
            slot=compactCubes?size:total*faces*faces;  // (cube maps over-allocated, as the original tool does)
            long pitchTex=bd==4?Math.Max(Al(w,32*bd),32*bd):Math.Max(Al(w,32),32);
            uint d0=0x80000002u|(uint)((pitchTex/32)<<22);
            uint d1=xf;
            uint d2=(uint)((w-1)|((h-1)<<13)|((faces-1)<<26));
            uint d3=bd==1?0xC14u:0xD10u;
            uint d4=(uint)((mips-1)<<6);
            int ps=PackedStart(w,h,mips);
            long mipaddr=mips>1&&ps>0?basesize:0;
            uint dim=cube?3u:1u;
            uint d5=(uint)mipaddr|(mips>1?0x800u:0u)|(dim<<9);
            var words=new uint[]{3,1,0,0,0,0xFFFF0000,0xFFFF0000,d0,d1,d2,d3,d4,d5};
            header=new byte[52];
            for(int i=0;i<13;i++){header[i*4]=(byte)(words[i]>>24);header[i*4+1]=(byte)(words[i]>>16);header[i*4+2]=(byte)(words[i]>>8);header[i*4+3]=(byte)words[i];}
            used=o-src;
            return output;
        }

        // An inflated pmt container -> an inflated smt container. compactCubes: without the room the original tool leaves
        // behind cube maps, which nothing reads (Or2XboxModel; the Scud Race stages are half the size that way).
        internal static byte[] Convert(byte[] p,bool compactCubes=false) {
            if(p.Length<0x10+24)throw new InvalidDataException("file too short");
            long sysz=U32(p,8),vidz=U32(p,12);
            const int S=0x10;long V=S+sysz;
            if(V+vidz>p.Length)throw new InvalidDataException("sizes don't match the file");
            long nobj=U32(p,S+4),ntex=U32(p,S+8);
            long tptr=24+nobj*60+4;   // system-relative
            long xpr=tptr+ntex*4;
            int xo=At(S+xpr+4,p)-4;
            if(p[xo]!=(byte)'X'||p[xo+1]!=(byte)'P'||p[xo+2]!=(byte)'R'||p[xo+3]!=(byte)'0')throw new InvalidDataException("XPR0 table not where expected (0x"+xpr.ToString("X")+")");
            var texs=new List<Texture>();
            for(long k=0;k<ntex;k++) {
                int o=At(S+xpr+12+k*20+20,p)-20;
                if(U32(p,o)!=0x00040001)throw new InvalidDataException("texture record "+k+" not recognised");
                texs.Add(new Texture{Rec=o,Off=U32(p,o+4),Fmt=U32(p,o+12)});
            }
            var meshes=new List<Mesh>();
            for(long oi=0;oi<nobj;oi++) {
                int qo=At(S+24+oi*60+60,p)-60;
                var q=new uint[15];for(int i=0;i<15;i++)q[i]=U32(p,qo+i*4);
                int ho=At(S+(long)q[5]+52,p)-52;
                uint nfmt=U32(p,ho+9*4);
                for(long j=0;j<nfmt;j++) {
                    int fo=At(S+(long)q[12]+j*44+32,p)-32;
                    uint streams=U32(p,fo),ibBytes=U32(p,fo+24);
                    if(streams>4)throw new InvalidDataException("mesh "+j+" not recognised");  // (its record holds four)
                    uint ip=U32(p,At(S+(long)q[1]+j*4+4,p)-4);
                    var vps=new uint[streams];
                    for(long k=0;k<streams;k++)vps[k]=U32(p,At(S+(long)q[2]+j*16+k*4+4,p)-4);
                    meshes.Add(new Mesh{Ip=ip,IbBytes=ibBytes,Vps=vps});
                }
            }
            var sysb=Slice(p,S,S+sysz);
            // --- textures
            var vid=new MemoryStream();var hdrs=new MemoryStream();
            long pcTexEnd=0;
            for(int k=0;k<texs.Count;k++) {
                var t=texs[k];long slot,used;byte[] hdr;
                byte[] data=ConvertTexture(p,V+t.Off,t.Fmt,compactCubes,out slot,out hdr,out used);
                pcTexEnd=Math.Max(pcTexEnd,t.Off+used);
                long off=vid.Length;
                vid.Write(data,0,data.Length);
                if(slot>data.Length)vid.Write(new byte[slot-data.Length],0,(int)(slot-data.Length));
                Put32(sysb,t.Rec-S+4,off);
                Put32(sysb,(int)(tptr+k*4),sysz+k*52);
                hdrs.Write(hdr,0,hdr.Length);
            }
            long xTexEnd=vid.Length;
            // --- vertex buffers: one region, kept in order, 8in32 swapped
            var vbRecs=new SortedSet<uint>();var ibRecs=new SortedSet<uint>();var ibSizes=new Dictionary<uint,uint>();
            foreach(var m in meshes){foreach(uint vp in m.Vps)vbRecs.Add(vp);ibRecs.Add(m.Ip);ibSizes[m.Ip]=m.IbBytes;}
            if(vbRecs.Count==0)throw new InvalidDataException("no vertex buffers");
            long pcVbStart=vbRecs.Min(r=>(long)U32(p,At(S+(long)r+8,p)-4));
            // Vertex data follows the last texture, sometimes after alignment padding (8 bytes in stage files,
            // up to 0x800 alignment in BK objects).
            if(pcVbStart-pcTexEnd<0||pcVbStart-pcTexEnd>0x800)throw new InvalidDataException("vertex data not after the textures (0x"+pcVbStart.ToString("X")+", 0x"+pcTexEnd.ToString("X")+")");
            byte[] vbRegion=Swap32(Slice(p,V+pcVbStart,V+vidz));
            vid.Write(vbRegion,0,vbRegion.Length);
            long vbh0=sysz+hdrs.Length;
            int i2=0;
            foreach(uint r in vbRecs) {
                Put32(sysb,At((long)r+8,sysb)-4,U32(p,S+(int)r+4)-pcVbStart+xTexEnd);
                Put32(sysb,(int)r+8,vbh0+i2*32);i2++;
            }
            // --- index buffers: from the system part, packed after the vertex data
            long ibh0=vbh0+vbRecs.Count*32;
            i2=0;
            foreach(uint r in ibRecs) {
                int ro=At((long)r+12,sysb)-12;
                long po=U32(p,S+ro+4);uint n=ibSizes[r];
                Put32(sysb,ro+4,vid.Length);
                Put32(sysb,ro+8,ibh0+i2*32);i2++;
                byte[] ib=Swap16(Slice(p,S+po,S+po+n));
                vid.Write(ib,0,ib.Length);
            }
            var outStream=new MemoryStream();
            byte[] head=Slice(p,0,0x10);
            long sysLen=sysb.Length+hdrs.Length+32L*(vbRecs.Count+ibRecs.Count);
            Put32(head,8,sysLen);Put32(head,12,vid.Length);
            outStream.Write(head,0,head.Length);
            outStream.Write(sysb,0,sysb.Length);
            hdrs.WriteTo(outStream);
            outStream.Write(new byte[32*(vbRecs.Count+ibRecs.Count)],0,32*(vbRecs.Count+ibRecs.Count));
            vid.WriteTo(outStream);
            return outStream.ToArray();
        }
    }
}
