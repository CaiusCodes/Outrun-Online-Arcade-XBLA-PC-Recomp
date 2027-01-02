using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Windows.Forms;
// tools\Test-ExtraCourses.ps1: the extra courses imports without any game, Coast 2 Coast or OutRun 2 files. The real files
// are compared with tools\compare_or2_import.py.
// OutRun 2: the stage files are made here, a small model in the PC layout (its converted hash comes from the research
// converter, pmt2smt.py) and a few bytes for the rest. From the Xbox version: a disc image with a small model in its layout
// (hash from tools\scud_daytona\c2c_xbox.py).
// Scud Race and Daytona: a small disc image is made here, with models of the original Xbox layout, collision, visibility
// and the three files the courses come from. MadeUpSha is the hash of what tools\scud_daytona\make_set.py makes of the same
// files (they are left in <data folder>\xbox-files; MadeUpHash below says how it is counted).
namespace Outrun.Setup {
    internal static class ExtraCoursesTests {
        const string ModelSha="01ff0672c3d8ae5db71810119e01b9c4c8b244e4caa6f3e08c3f37897c49eef9",ConvertedSha="08f7f45eabb0844f2709365e942479a67f5f1ba1418513881688eafe281a1042";
        static readonly string[] Names={"cs_CS_#_pmt","cs_CS_#_bin","cs_ENV_#_pmt","cs_ENV_#_bin","coli_CS_#_bin","maya_spl_#_bin","obj_course_obj_cs_#_pmt","obj_course_obj_sky_#_pmt","oso_cs_#","oso_dyn_cs_#_bin","scn_env_fog_#_bin","scn_env_sun_#_bin"};
        // The files of a stage in reverse as the game's stage table spells them ('#' = PALM_R, '~' = palm_r); the last one is the OutRun 2
        // stages' only. The made-up copies have '#' for both.
        static readonly string[] ReverseNames={"cs_CS_#_pmt","cs_CS_#_bin","cs_ENV_#_pmt","cs_ENV_#_bin","coli_CS_#_bin","maya_spl_#_bin","obj_course_obj_cs_~_pmt","oso_cs_~","scn_env_fog_#_bin","scn_env_sun_#_bin","oso_dyn_cs_~_bin"};
        const int All=495,Normal=180,Or2Reverse=165,OriginalReverse=150;  // files of a whole copy, and of its three sets
        static readonly CancellationToken Go=CancellationToken.None;
        static void Quiet(int percent,string text){}
        static void Check(bool value,string message){if(!value)throw new Exception(message);}
        // The font Windows' own controls really get (GDI): the launcher fonts only if LauncherLook gave them to GDI too.
        static string GdiFace(Font font) {
            using(var g=Graphics.FromHwnd(IntPtr.Zero)){IntPtr dc=g.GetHdc(),h=font.ToHfont();
                try{IntPtr old=SelectObject(dc,h);var name=new StringBuilder(64);GetTextFace(dc,name.Capacity,name);SelectObject(dc,old);return name.ToString();}
                finally{DeleteObject(h);g.ReleaseHdc(dc);}}
        }
        [DllImport("gdi32.dll")]static extern IntPtr SelectObject(IntPtr dc,IntPtr thing);
        [DllImport("gdi32.dll")]static extern bool DeleteObject(IntPtr thing);
        [DllImport("gdi32.dll",CharSet=CharSet.Unicode)]static extern int GetTextFace(IntPtr dc,int count,StringBuilder name);
        static Exception Fails(Action action,string message){try{action();}catch(Exception ex){return ex;}throw new Exception(message);}
        static string Sha(byte[] data){using(var h=SHA256.Create())return BitConverter.ToString(h.ComputeHash(data)).Replace("-","").ToLowerInvariant();}

        // One object with one mesh and one 64x64 DXT1 texture with 7 mips.
        static byte[] Model() {
            var system=new byte[280];Action<int,uint> put=(o,v)=>Buffer.BlockCopy(BitConverter.GetBytes(v),0,system,o,4);
            put(4,1);put(8,1);put(28,224);put(32,232);put(44,128);put(72,180);
            system[92]=(byte)'X';system[93]=(byte)'P';system[94]=(byte)'R';system[95]=(byte)'0';
            put(104,0x00040001);put(116,(0x0Cu<<8)|(7u<<16)|(6u<<20)|(6u<<24));put(164,1);put(180,1);put(204,8);put(208,16);
            put(224,248);put(232,260);put(252,272);put(264,2872);for(int i=0;i<8;i++)system[272+i]=(byte)(i+1);
            var video=new byte[2888];video[0]=(byte)'D';video[1]=(byte)'D';video[2]=(byte)'S';video[3]=(byte)' ';
            for(int i=0;i<2744;i++)video[128+i]=(byte)(i*7+(i>>8)*13);
            for(int i=0;i<16;i++)video[2872+i]=(byte)(0xA0+i);
            return new uint[]{6,1,280,2888}.SelectMany(v=>BitConverter.GetBytes(v)).Concat(system).Concat(video).ToArray();
        }
        // The files in reverse of a made-up copy: "Stage/PALM_R/<name>" and what is in it. Some more that the game doesn't open, as the real ones.
        static IEnumerable<KeyValuePair<string,byte[]>> ReverseFiles(string salt,byte[] model) {
            foreach(string code in ExtraSet.OutRun2Reverse.Codes.Concat(ExtraSet.OriginalReverse.Codes)) {
                foreach(string name in ReverseNames.Take(ExtraSet.OutRun2Reverse.Codes.Contains(code)?11:10))yield return On("Stage/"+code+"/"+name.Replace('~','#').Replace("#",code)+".sz",name.EndsWith("_pmt")?model:Zlib.Compress(Encoding.ASCII.GetBytes(salt+code+name)));
                yield return On("Stage/"+code+"/obj_course_obj_sky_"+code+"_pmt.sz",Pattern(50,8));
            }
            yield return On("Stage/BEAC_R/oso_dyn_cs_BEAC_R_bin.sz",Pattern(50,9));yield return On("Stage/PALM_R/oso_cs_PALM_R_test.sz",Pattern(50,9));
        }
        static void MakeSource(string root,string salt,bool reverse=true) {
            Directory.CreateDirectory(Path.Combine(root,"Scripts","bin"));byte[] model=Zlib.Compress(Model());
            foreach(string code in ExtraSet.OutRun2.Codes) {
                string stage=Path.Combine(root,"Stage",code);Directory.CreateDirectory(stage);
                foreach(string name in Names)File.WriteAllBytes(Path.Combine(stage,name.Replace("#",code)+".sz"),name.EndsWith("_pmt")?model:Zlib.Compress(Encoding.ASCII.GetBytes(salt+code+name)));
            }
            if(reverse)foreach(var f in ReverseFiles(salt,model)){string path=Path.Combine(root,f.Key);Directory.CreateDirectory(Path.GetDirectoryName(path));File.WriteAllBytes(path,f.Value);}
            File.WriteAllText(Path.Combine(root,"Stage","PALM","desktop.ini"),"not a game file");
        }
        // Every file below `root` with its hash and write time (times only for the player's folder).
        static string Snapshot(string root,bool times=false) {
            return String.Join("\n",Directory.GetFiles(root,"*",SearchOption.AllDirectories).OrderBy(p=>p,StringComparer.Ordinal).Select(p=>p.Substring(root.Length)+" "+Sha(File.ReadAllBytes(p))+(times?" "+File.GetLastWriteTimeUtc(p).Ticks:"")));
        }
        static void Unchanged(PortableGame game,string before,string what) {
            Check(Snapshot(game.Resources)==before,what+": resources changed");
            Check(Directory.GetDirectories(game.Resources,".import-*").Length==0,what+": staging left behind");
        }

        [STAThread]static int Main(string[] args) {
            Application.SetCompatibleTextRenderingDefault(false);  // as the launcher (Program.cs): labels in GDI, as MeasureText; else the pictures break lines elsewhere
            try {
                string root=Path.GetFullPath(args[0]),c2c=Path.Combine(root,"C2C #1 \u00e9"),resources=Path.Combine(root,"game","resources");
                MakeSource(c2c,"a");Directory.CreateDirectory(resources);

                // The converter.
                Check(Sha(Model())==ModelSha,"The test model isn't the one the hash was made from");
                Check(Sha(Or2Model.Convert(Model()))==ConvertedSha,"Converted model differs from pmt2smt.py");
                var bad=Model();bad[16+180]=5;Fails(()=>Or2Model.Convert(bad),"Five vertex streams accepted");
                bad=Model();bad[12]++;Fails(()=>Or2Model.Convert(bad),"Wrong sizes accepted");
                Fails(()=>Or2Model.Convert(new byte[20]),"Short file accepted");
                byte[] packed=Zlib.Compress(Model());Check(Zlib.Decompress(packed).SequenceEqual(Model()),"zlib round trip");
                Fails(()=>Zlib.Decompress(packed.Take(packed.Length/2).ToArray()),"Cut-off file accepted");
                packed[packed.Length-1]^=1;Fails(()=>Zlib.Decompress(packed),"Wrong checksum accepted");
                Console.WriteLine("PASS: model matches pmt2smt.py; damaged models and files refused");

                // The folder check.
                Check(Or2Courses.CheckSource(c2c)==null,"Good folder refused: "+Or2Courses.CheckSource(c2c));
                Check(Or2Courses.CheckSource(Path.Combine(root,"none"))!=null&&Or2Courses.CheckSource(null)!=null,"Missing folder accepted");
                Check(Or2Courses.CheckSource(Path.Combine(c2c,"Stage"))!=null,"Stage folder itself accepted");
                string hole=Path.Combine(c2c,"Stage","CAPE","oso_cs_CAPE.sz");File.Move(hole,hole+".away");
                string told=Or2Courses.CheckSource(c2c);Check(told!=null&&told.Contains("oso_cs_CAPE.sz"),"Missing file not named: "+told);File.Move(hole+".away",hole);
                string source=Snapshot(c2c,true);
                Console.WriteLine("PASS: whole folder accepted; missing folder, wrong folder and missing file refused");

                // A first import: into a game with another set, saves and a full screen outrun.toml.
                Directory.CreateDirectory(Path.Combine(resources,"extra","Stage","OTHER"));Directory.CreateDirectory(Path.Combine(resources,"userdata"));
                string other=Path.Combine(resources,"extra","Stage","OTHER","x.sz"),otherList=Path.Combine(resources,"extra","other-manifest.txt"),pc=Path.Combine(resources,"pc-settings.toml");
                File.WriteAllText(other,"other set");File.WriteAllText(otherList,"other list");File.WriteAllText(Path.Combine(resources,"userdata","save.dat"),"save");
                File.WriteAllText(Path.Combine(resources,"outrun.toml"),"fullscreen = true\n");
                var game=new PortableGame(Path.GetDirectoryName(resources));
                Fails(()=>game.ImportExtraCourses(c2c,Quiet,Go),"Import accepted before the game is there");
                game.ReadyForTest=true;string before=Snapshot(resources);
                Check(game.ExtraCoursesInstalled()==-1&&!game.ExtraCoursesPresent()&&game.ExtraC2cFolder==null,"Empty state wrong");
                foreach(int n in new[]{1,8,16,17,33,49}) {
                    game.AfterMoveForTest=i=>{if(i==n)throw new IOException("Injected");};
                    Check(Fails(()=>game.ImportExtraCourses(c2c,Quiet,Go),"Failure "+n+" not surfaced").Message=="Injected","Import has fewer than "+n+" moves");Unchanged(game,before,"First import, failure "+n);
                }
                game.AfterMoveForTest=null;
                foreach(int percent in new[]{0,40,95}) {
                    var stop=new CancellationTokenSource();
                    var error=Fails(()=>game.ImportExtraCourses(c2c,(p,s)=>{if(p>=percent)stop.Cancel();},stop.Token),"Cancel ignored");Check(error is OperationCanceledException,"Cancel: "+error);Unchanged(game,before,"Cancel at "+percent);
                }
                Fails(()=>game.ImportExtraCourses(resources,Quiet,Go),"The game's own folder accepted");
                int files=game.ImportExtraCourses(c2c,Quiet,Go).Written.Count;
                Check(files==All&&game.ExtraCoursesInstalled()==All&&game.ExtraCoursesPresent(),"Installed "+files+", listed "+game.ExtraCoursesInstalled());
                Check(File.ReadAllText(other)=="other set"&&File.ReadAllText(otherList)=="other list","Import touched another set");
                Check(!Directory.GetFiles(Path.Combine(resources,"extra"),"desktop.ini",SearchOption.AllDirectories).Any(),"A file that isn't the game's was copied");
                Check(Sha(Zlib.Decompress(File.ReadAllBytes(Path.Combine(resources,"extra","Stage","LAKE","cs_CS_LAKE_smt.sz"))))==ConvertedSha,"Installed model wrong");
                Check(File.ReadAllBytes(Path.Combine(resources,"extra","Stage","LAKE","oso_cs_LAKE.sz")).SequenceEqual(File.ReadAllBytes(Path.Combine(c2c,"Stage","LAKE","oso_cs_LAKE.sz"))),"Copied file differs");
                Check(game.ExtraC2cFolder==c2c&&File.ReadAllText(pc).Contains("extra_c2c_folder = \""+c2c.Replace("\\","\\\\")+"\"\n"),"Folder setting wrong: "+game.ExtraC2cFolder);
                Check(File.ReadAllText(pc).Contains("fullscreen = true"),"New pc-settings.toml lost full screen");
                Check(Snapshot(c2c,true)==source,"The player's folder changed");
                Console.WriteLine("PASS: import, other set kept, settings; failed and cancelled imports change nothing");

                // Again from another folder, over the first one.
                string second=Path.Combine(root,"second");MakeSource(second,"b");File.AppendAllText(pc,"outrun_hud = 1\n");before=Snapshot(resources);
                foreach(int n in new[]{1,8,33,49}) {
                    game.AfterMoveForTest=i=>{if(i==n)throw new IOException("Injected");};Fails(()=>game.ImportExtraCourses(second,Quiet,Go),"Failure not surfaced");Unchanged(game,before,"Second import, failure "+n);
                }
                game.AfterMoveForTest=null;
                string damaged=Path.Combine(second,"Stage","IMPE","coli_CS_IMPE_bin.sz");byte[] whole=File.ReadAllBytes(damaged);
                File.WriteAllBytes(damaged,whole.Take(whole.Length-3).ToArray());
                Check(Fails(()=>game.ImportExtraCourses(second,Quiet,Go),"Damaged file accepted").Message.Contains("coli_CS_IMPE_bin.sz"),"Damaged file not named");Unchanged(game,before,"Damaged file");
                File.WriteAllBytes(damaged,whole);game.ImportExtraCourses(second,Quiet,Go);
                string settings=File.ReadAllText(pc);Check(game.ExtraC2cFolder==second&&settings.Split('\n').Count(l=>l.StartsWith("extra_c2c_folder"))==1&&settings.Contains("outrun_hud = 1"),"Second folder setting wrong");
                Console.WriteLine("PASS: adding again replaces; a damaged file changes nothing");

                // The manifest check.
                string manifest=Path.Combine(resources,"extra","or2-manifest.txt"),list=File.ReadAllText(manifest);
                File.WriteAllText(manifest,list.Replace("Stage/PALM/oso_cs_PALM.sz","Stage/../../outrun.toml"));Check(game.ExtraCoursesInstalled()==-1,"A path outside the set accepted");
                File.WriteAllText(manifest,list.Replace("import v1","import v2"));Check(game.ExtraCoursesInstalled()==-1,"Another manifest version accepted");
                File.WriteAllText(manifest,list);string one=Path.Combine(resources,"extra","Stage","SNOW","cs_CS_SNOW_smt.sz");File.Move(one,one+".away");
                Check(game.ExtraCoursesInstalled()==-1&&game.ExtraCoursesPresent(),"Missing file not noticed");File.Move(one+".away",one);Check(game.ExtraCoursesInstalled()==All,"Intact set not recognised");

                // A swap cut off by a crash: a stage folder already moved away, nothing put in its place.
                before=Snapshot(resources);string id=".import-"+Guid.NewGuid().ToString("N"),journal=Path.Combine(resources,".import-journal.json");
                Directory.CreateDirectory(Path.Combine(resources,id,"backup"));Directory.Move(Path.Combine(resources,"extra","Stage","PALM"),Path.Combine(resources,id,"backup","0"));
                game.WriteJson(journal,new ImportJournal{stage=id,moves=new List<ImportMove>{new ImportMove{target="extra/Stage/PALM",backup="backup/0",existed=true},new ImportMove{target="extra/or2-manifest.txt",backup="backup/1",existed=true}}});
                game.Recover();Unchanged(game,before,"Recovery");Check(!File.Exists(journal),"Journal left behind");
                foreach(string target in new[]{"extra/Stage/../assets","extra/readme.txt","extra/Stage","extra/Stage/PALM/x.sz"}) {
                    game.WriteJson(journal,new ImportJournal{stage=id,moves=new List<ImportMove>{new ImportMove{target=target,backup="backup/0",existed=false}}});
                    Fails(()=>game.Recover(),"Journal target accepted: "+target);File.Delete(journal);Unchanged(game,before,"Journal target "+target);
                }
                Console.WriteLine("PASS: manifest check; recovery after a crash; bad journal targets refused");

                // Remove.
                foreach(int n in new[]{1,9,17,33,49}) {
                    game.AfterMoveForTest=i=>{if(i==n)throw new IOException("Injected");};Check(Fails(()=>game.RemoveExtraCourses(),"Failure not surfaced").Message=="Injected","Remove has fewer than "+n+" moves");Unchanged(game,before,"Remove, failure "+n);
                }
                game.AfterMoveForTest=null;game.RemoveExtraCourses();
                Check(!game.ExtraCoursesPresent()&&game.ExtraC2cFolder==null&&File.ReadAllText(pc)==settings.Replace("extra_c2c_folder = \""+second.Replace("\\","\\\\")+"\"\n",""),"Remove left something, or changed other settings");
                Check(File.ReadAllText(other)=="other set"&&File.ReadAllText(otherList)=="other list"&&File.ReadAllText(Path.Combine(resources,"userdata","save.dat"))=="save","Remove touched other files");
                before=Snapshot(resources);game.RemoveExtraCourses();Unchanged(game,before,"Removing twice");
                Directory.Delete(Path.GetDirectoryName(other),true);File.Delete(otherList);game.ImportExtraCourses(c2c,Quiet,Go);game.RemoveExtraCourses();
                Check(!Directory.Exists(game.ExtraPath),"Empty extra folder left behind");
                Check(Snapshot(c2c,true)==source,"The player's folder changed");
                // Read-only files, and a copy with upper-case names.
                string big=Path.Combine(root,"UPPER");MakeSource(big,"a");
                foreach(string p in Directory.GetFiles(Path.Combine(big,"Stage","LAKE"))){File.Move(p,p+".x");File.Move(p+".x",Path.Combine(Path.GetDirectoryName(p),Path.GetFileName(p).ToUpperInvariant()));}
                File.SetAttributes(pc,FileAttributes.ReadOnly);Check(game.ImportExtraCourses(big,Quiet,Go).Errors.Count==0&&game.ExtraCoursesInstalled()==All,"Upper-case names: "+game.ExtraCoursesInstalled()+" files");
                foreach(string p in Directory.GetFiles(Path.Combine(resources,"extra","Stage","LAKE")))File.SetAttributes(p,FileAttributes.ReadOnly);
                File.SetAttributes(pc,FileAttributes.ReadOnly);game.RemoveExtraCourses();
                Check(!game.ExtraCoursesPresent()&&game.ExtraC2cFolder==null&&!File.Exists(journal)&&Directory.GetDirectories(resources,".import-*").Length==0,"Read-only files got in the way");
                // A file in use can't be deleted: that is no failure, and the waste goes at the next start.
                game.ImportExtraCourses(c2c,Quiet,Go);string used=Path.Combine(resources,"extra","or2-manifest.txt");
                using(new FileStream(used,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete)){game.RemoveExtraCourses();Check(!game.ExtraCoursesPresent()&&!File.Exists(journal),"A file in use got in the way");}
                game.Recover();Check(Directory.GetDirectories(resources,".import-*").Length==0,"Staging left behind");
                Console.WriteLine("PASS: remove; read-only files, files in use, upper-case names");
                LongPlaces();
                C2cDisc(root,game,c2c);Reverse(root);XboxFiles(root);OtherCopies(root);XboxImport(root,game,c2c);Texts();
                foreach(bool night in new[]{false,true})foreach(int language in PortableGame.LanguageIds)Window(root,game,c2c,language,night);  // (the two looks have fonts of other widths)
                Check(ExtraTexts.Missing.Count==0,"Texts without translations: "+String.Join(" / ",ExtraTexts.Missing));
                Console.WriteLine("PASS: all extra courses checks passed");return 0;
            }catch(Exception ex){Console.Error.WriteLine(ex);return 1;}
        }

        // ---------------------------------------------------------------- Scud Race and Daytona
        const string C2cModelSha="a4440f67e67a7b3df571d5af783753abde372faa1e9436b2e2f64bacf21a3510";
        const string MadeUpSha="31d4c364a9c0c36d9cd62ff4f1f45acc7264de420d97703bcb93999c13d93bd7";
        static byte[] Pack(params object[] parts) {
            var all=new List<byte>();
            foreach(object p in parts) {
                if(p is int)all.AddRange(BitConverter.GetBytes((int)p));else if(p is uint)all.AddRange(BitConverter.GetBytes((uint)p));
                else if(p is ushort)all.AddRange(BitConverter.GetBytes((ushort)p));else if(p is short)all.AddRange(BitConverter.GetBytes((short)p));
                else if(p is float)all.AddRange(BitConverter.GetBytes((float)p));else if(p is byte)all.Add((byte)p);
                else if(p is string)all.AddRange(Encoding.ASCII.GetBytes((string)p));else if(p is byte[])all.AddRange((byte[])p);
                else foreach(object one in (Array)p)all.AddRange(Pack(one));
            }
            return all.ToArray();
        }
        static byte[] Fill(byte[] data,int step){return data.Concat(new byte[(step-data.Length%step)%step]).ToArray();}
        static byte[] Pattern(int size,int seed){var r=new Random(seed);var b=new byte[size];r.NextBytes(b);return b;}

        // A model of the original Xbox game with two objects: roads (a quad list, a triangle list and a strip; the last one
        // transparent; two nodes, a matrix) and water (bump-mapped, two vertex streams). Four textures: DXT1 with holes,
        // 32-bit in Morton order with three levels, a DXT5 cube map with two levels, 32-bit 8x2.
        // `c2c`: the same in the layout of Coast 2 Coast: strips only, a detail level, whole numbers for the sharpness, a cube
        // map with one level, longer parts, primitives and colours. The second object's header counts from itself, as in
        // one old file of the disc.
        static byte[] XboxModel(bool c2c=false) {
            var video=new List<byte>();var records=new List<byte>();int none=-1;
            var cube=Enumerable.Range(0,6).SelectMany(f=>Fill(Pattern(c2c?64:64+16,30+f),128)).ToArray();
            foreach(var t in new[]{Tuple.Create(0x0331002A|0x0C00,Pack(Enumerable.Repeat(Pack((ushort)0,(ushort)1,0xFFFFFFFF),4).ToArray())),Tuple.Create(0x0233002A|0x0600,Pattern(84*4,1)),
                Tuple.Create((c2c?0x0331002E:0x0332002E)|0x0F00,cube),Tuple.Create(0x0131002A|0x0700,Pattern(64,2))}) {
                records.AddRange(Pack(0x40001,video.Count,0,t.Item1,0));video.AddRange(Fill(t.Item2,128));
            }
            var system=new List<byte>(Pack(0,2,4,0,0,0,new int[30],0,new int[4],"XPR0",0,0,records.ToArray()));
            for(int o=0;o<2;o++) {
                bool water=o==1;int stride=water?44:24,count=12,streams=water?2:1;var vertexAt=new int[4];var indices=water?new ushort[]{0,1,4,5}:c2c?new ushort[]{0,1,4,5, 1,2,5,6, 0,1,2,3}:new ushort[]{0,1,5,4, 0,1,5,5,6,0,9,10,8, 0,1,2,3};
                for(int k=0;k<streams;k++) {
                    vertexAt[k]=video.Count;
                    for(int i=0;i<count;i++)video.AddRange(Pack((float)(i%4)+k,(float)(i/4),0.3f*i,0x12345678u*(uint)(i+1),i/12f,0.25f,water?Pack(0.5f,i/3f,1f,0f,0.1f*i):new byte[0]));
                }
                int header=system.Count,at=header+(c2c?52:48);var place=new Dictionary<string,int>();var blocks=new List<byte>();
                Action<string,byte[]> add=(name,data)=>{place[name]=at+blocks.Count;blocks.AddRange(data);};
                if(c2c)add("nodes",water?Pack(2,1.5f,1f,0.5f,2f,0,0,-1,-1,-1,0,-1,-1,-1):Pack(1,1.5f,1f,0.5f,2f,0,0,-1,1,-1,0,1,-1,-1, 0x22,1.5f,1f,0.5f,2f,0,3,0,-1,-1,1,-1,-1,-1));
                else add("nodes",water?Pack(2,1.5f,1f,0.5f,2f,0,0,-1,-1,-1,0,-1,-1,-1):Pack(1,1.5f,1f,0.5f,2f,0,0,-1,1,-1,0,-1,-1,-1, 0x22,1.5f,1f,0.5f,2f,0,3,0,-1,-1,1,-1,-1,-1));
                add("matrices",water?new byte[0]:Pack(1f,0f,0f,0f,0f,1f,0f,0f,0f,0f,1f,0f,5f,6f,7f,1f));
                add("lists",water?Pack(0,1):Pack(0,1,1,1));
                add("groups",water?Pack(0,0,-1,1,0):Pack(0,0,-1,2,0, 0,-1,2,0,1));
                if(c2c) {
                    add("parts",water?Pack(4,0,0,1,1f,2f,3f,4f):Pack(0,0,0,1,1f,2f,3f,4f, 1,1,1,1,1f,2f,3f,4f, 8,0,2,1,1f,2f,3f,4f));
                    add("primitives",water?Pack(6,0,2,4):Pack(6,0,2,4, 6,4,2,4, 6,8,2,4));
                }else add("parts",water?Pack(4,0,0,1):Pack(0,0,0,1, 1,1,1,1, 8,0,2,1));
                if(!c2c)add("primitives",water?Pack(6,0,2,1):Pack(8,0,1,2, 5,4,3,1, 6,13,2,1));
                add("formats",Pack(streams,new int[5],indices.Length*2,count*stride,water?0:0x112,stride,water?3:0));
                byte[] unused=Pack(c2c?0x22400:0,0,0,0,none);
                if(c2c)add("materials",Pack(0,0x5400,0x26400,0,-3,0,0,0x22400,7,2,0,2,unused,unused, 0,0x5401,0x24C00,0,0,0,1,0x22400,0,0,0,3,unused,unused));
                else add("materials",Pack(0,0x5401,0x489000,0,-2.5f,0,0,0x4AD000,7,1.9f,0,2,unused,unused, 0,0x5401,0x92000,0,0f,0,1,0x10C89000,0,0f,0,3,unused,unused));
                add("colours",Pack(Pattern(68,3+o),new byte[c2c?4:0]));add("runtime",new byte[2*20]);
                int table=at+blocks.Count;add("vertices",Pack(Enumerable.Range(0,4).Select(i=>table+16+i*12).ToArray(),Enumerable.Range(0,4).Select(i=>Pack(0,vertexAt[i],0)).ToArray()));
                table=at+blocks.Count;add("indices",Pack(table+4,0,table+16,0,indices));
                var record=Pack(0,place["indices"],place["vertices"],place["runtime"],place["matrices"],header,header,place["nodes"],place["lists"],place["groups"],place["parts"],place["primitives"],place["formats"],place["materials"],place["colours"]);
                for(int i=0;i<60;i++)system[24+o*60+i]=record[i];
                int from=c2c&&water?header:0;
                if(c2c)system.AddRange(Pack(new[]{"nodes","matrices","lists","groups","parts","primitives","formats","materials","colours"}.Select(n=>place[n]-from).ToArray(),1,water?1:3,2,1));
                else system.AddRange(Pack(0x30,new int[8],1,2,1));
                system.AddRange(Fill(blocks.ToArray(),4));
            }
            return Pack(2,4,system.Count,video.Count,system.ToArray(),video.ToArray());
        }
        // Three course sections; `nodes` of each object of the model.
        static byte[] Visibility(params int[] nodes) {
            int table=8+nodes.Length*4;var body=new List<byte>(Pack(0,0,nodes.Select((n,i)=>table+i*20).ToArray()));
            foreach(int n in nodes)body.AddRange(Pack(12,16,12,(short)0,(short)-1,(short)(n-1),(short)-1));
            return Pack(body.Count,body.ToArray());
        }
        static byte[] Collision() {
            var blocks=new[]{new byte[64],new byte[32],new byte[16],Enumerable.Range(0,3).SelectMany(i=>Pack(Enumerable.Repeat((float)i,16).ToArray(),1f,0.5489f,0f,0.999999f)).ToArray(),new byte[144],new byte[16],Fill(Pack((ushort)0,(ushort)1,(ushort)2),16),new byte[16]};
            int at=64;return Pack("COLI0105",3,0,blocks.Select(b=>{int start=at;at+=b.Length;return start;}).ToArray(),new byte[16],blocks);
        }
        static byte[] GameZip(byte[] data,bool gzip) {
            if(!gzip)return Zlib.Compress(data);
            using(var m=new MemoryStream()){using(var z=new System.IO.Compression.GZipStream(m,System.IO.Compression.CompressionMode.Compress,true))z.Write(data,0,data.Length);return Pack("or2 "+data.Length+" ",m.ToArray());}
        }
        static uint NameHash(string name){uint v=0;foreach(char c in name.ToUpperInvariant())v=unchecked(v*131+c);return v;}
        // The files of the made-up disc, by name.
        static Dictionary<string,byte[]> MadeUpFiles(string salt) {
            var files=new Dictionary<string,byte[]>();byte[] model=GameZip(XboxModel(),true),model2=GameZip(XboxModel(),false);
            string[] codes={"6A","6B","6C","6D","7A","7B","7C"};
            foreach(string c in codes) {
                files["CS_CS_"+c+"_SMT.GZ"]=files["CS_ENV_"+c+"_SMT.GZ"]=model;files["OBJ_COURSE_OBJ_SKY_"+c+"_SMT.GZ"]=model2;if(c=="6A"||c=="7B")files["OBJ_COURSE_OBJ_CS_"+c+"_SMT.GZ"]=model2;
                files["CS_CS_"+c+"_SIN.GZ"]=GameZip(Visibility(2,1),false);files["CS_ENV_"+c+"_SIN.GZ"]=GameZip(Visibility(2,1),true);files["COLI_CS_"+c+"_BIN.GZ"]=GameZip(Collision(),c=="6B");
                foreach(string t in new[]{"MAYA_SPL_","SCN_ENV_FOG_","SCN_ENV_SUN_"})files[t+c+"_BIN.GZ"]=GameZip(Encoding.ASCII.GetBytes(salt+t+c),false);
            }
            // CSCDATA.BIN: seven stages (their numbers are 20-26) and two forks, the second a goal area.
            var data=new List<byte>(new byte[16+9*4]);var at=new List<int>();
            for(int i=0;i<9;i++) {
                bool fork=i>=7,goal=i==8;string name=fork?"coli_BK_1N":"coli_CS_"+codes[i];var w=new int[61];w[0]=20+i;w[1]=goal?99:5;w[3]=61*4;w[4]=99;w[14]=fork||i%2==1?99:3;w[17]=6;w[27]=0x00640010+i;w[29]=4;
                w[46]=61*4+16;w[48]=0x70000+(fork?244:100+i*10);at.Add(data.Count);
                byte[] rest=Pack((ushort)0,(ushort)4,3.6f,0,(ushort)(20+i),(ushort)3,4.1f,0,(ushort)0xFFFF,(ushort)0,0f,0);
                for(int k=49;k<61;k++)w[k]=BitConverter.ToInt32(BitConverter.GetBytes(k*1.5f+i),0);
                data.AddRange(Pack(w,name,new byte[16-name.Length],rest));
            }
            byte[] csc=data.ToArray();Pack(16,7,16+7*4,2,at.ToArray()).CopyTo(csc,0);files["CSCDATA.BIN"]=csc;
            // default.xbe: the table of section ranges somewhere in it. (A stage with one range fixes where a row starts.)
            var ranges=new List<byte>();for(int i=0;i<7;i++)ranges.AddRange(Fill(i==3?Pack((short)0,(short)50,-1):Pack((short)5,(short)20,(short)30,(short)(90+i),-1),64));
            files["default.xbe"]=Pack("XBEH",Pattern(5000,9).Select(b=>(byte)(b&0x7F)).ToArray(),ranges.ToArray(),new byte[900]);
            // SCRIPTDATA.BIN: the two courses and their times.
            Func<int[],int[]> course=stages=>stages.SelectMany((s,i)=>new[]{0,0,0,0,s,i<stages.Length-1?0:1,i<stages.Length-1&&stages.Length==4?i+1:-1,i<stages.Length-1&&stages.Length==3?i+1:-1,0,0,0,0,0}).ToArray();
            var script=new[]{Tuple.Create("ScudCourse",4,Pack(course(new[]{0,1,2,3}))),Tuple.Create("OutrunTimes_SCUD",4,Pack(80,48,55,52)),Tuple.Create("DaytonaCourse",3,Pack(course(new[]{5,6,4}))),Tuple.Create("OutrunTimes_DAYTONA",3,Pack(84,130,25))};
            int start=8+4*12;files["SCRIPTDATA.BIN"]=Pack(4,0,script.Select(b=>{int from=start;start+=b.Item3.Length;return Pack(NameHash(b.Item1),b.Item2,from);}).ToArray(),script.Select(b=>b.Item3).ToArray());
            return files;
        }
        // A disc image as an Xbox reads it: XDVDFS with default.xbe and media\data1.cvm and data2.cvm (ISO 9660 behind a header).
        static byte[] MadeUpImage(Dictionary<string,byte[]> files,string media="media") {
            Func<IEnumerable<KeyValuePair<string,byte[]>>,byte[]> volume=content=>{
                var list=content.OrderBy(f=>f.Key,StringComparer.Ordinal).ToList();int folder=4*2048,sector=18+4;var body=new List<byte>();var entries=new List<byte>();
                Action<byte[],int,int,byte> entry=(name,where,size,flags)=>{
                    int length=(33+name.Length+1)/2*2;if(entries.Count%2048+length>2048)entries.AddRange(new byte[2048-entries.Count%2048]);
                    entries.AddRange(Pack((byte)length,(byte)0,where,0,size,0,new byte[7],flags,new byte[6],(byte)name.Length,name,new byte[length-33-name.Length]));
                };
                entry(new byte[1],18,folder,2);entry(new byte[]{1},18,folder,2);byte[] self=entries.Take(34).ToArray();
                foreach(var f in list){entry(Encoding.ASCII.GetBytes(f.Key+";1"),sector+body.Count/2048,f.Value.Length,0);body.AddRange(Fill(f.Value,2048));}
                Check(entries.Count<=folder,"Test volume: too many files");
                return Pack("CVMH",new byte[3*2048-4],new byte[16*2048],(byte)1,"CD001",new byte[150],self,new byte[2048-156-34],new byte[2048],entries.ToArray(),new byte[folder-entries.Count],body.ToArray());
            };
            byte[] one=Fill(volume(files.Where(f=>f.Key=="SCRIPTDATA.BIN")),2048),two=Fill(volume(files.Where(f=>f.Key!="SCRIPTDATA.BIN"&&f.Key!="default.xbe")),2048),exe=files["default.xbe"];
            Func<int,int,int,byte,string,byte[]> node=(right,sector,size,flags,name)=>Fill(Pack((ushort)0,(ushort)right,sector,size,flags,(byte)name.Length,name),4);
            int exeAt=35,oneAt=exeAt+(exe.Length+2047)/2048,twoAt=oneAt+one.Length/2048;byte[] first=node(7,exeAt,exe.Length,0,"default.xbe"),inner=node(6,oneAt,one.Length,0,"data1.cvm");
            Check(first.Length==28&&inner.Length==24,"Test image: folder layout");
            const string Magic="MICROSOFT*XBOX*MEDIA";
            return Pack(new byte[32*2048],Magic,33,2048,new byte[2048-20-8-20],Magic,Fill(Pack(first,node(0,34,2048,16,media)),2048),Fill(Pack(inner,node(0,twoAt,two.Length,0,"data2.cvm")),2048),Fill(exe,2048),one,two);
        }
        // The files of the made-up Coast 2 Coast disc, by path, and its image: XDVDFS with plain folders (as chains of names).
        static Dictionary<string,byte[]> C2cFiles(string salt) {
            var files=new Dictionary<string,byte[]>{{"default.xbe",Pattern(3000,4)},{"Sound/00.wma",Pattern(100,5)}};byte[] model=Zlib.Compress(XboxModel(true));
            foreach(string code in ExtraSet.OutRun2.Codes) {
                foreach(string name in Names)files["Stage/"+code+"/"+name.Replace("#",code)+".sz"]=name.EndsWith("_pmt")?model:Zlib.Compress(Encoding.ASCII.GetBytes(salt+code+name));
                files["Stage/"+code+"/obj_course_obj_bk_"+code+"_pmt.sz"]=Pattern(50,6);  // (not used: never read)
            }
            foreach(var f in ReverseFiles(salt,model))files.Add(f.Key,f.Value);
            return files;
        }
        static byte[] C2cImage(Dictionary<string,byte[]> files) {
            const string Magic="MICROSOFT*XBOX*MEDIA";var body=new List<byte>();Func<int> next=()=>34+body.Count/2048;
            Func<List<Tuple<string,int,int,int>>,byte[]> table=entries=>{
                var data=new List<byte>();
                foreach(var e in entries) {
                    int size=(14+e.Item1.Length+3)/4*4;Func<int,int> start=at=>at%2048+size>2048?(at/2048+1)*2048:at;
                    int here=start(data.Count);while(data.Count<here)data.Add(0xFF);
                    int after=here+size,follow=e==entries[entries.Count-1]?0:after;
                    if(follow>0){int nextSize=(14+entries[entries.IndexOf(e)+1].Item1.Length+3)/4*4;if(follow%2048+nextSize>2048)follow=(follow/2048+1)*2048;}
                    data.AddRange(Fill(Pack((ushort)0,(ushort)(follow/4),e.Item2,e.Item3,(byte)e.Item4,(byte)e.Item1.Length,e.Item1),4));
                }
                return Fill(data.ToArray(),2048);
            };
            Func<string,byte[]> folder=null;folder=path=>{
                var entries=new List<Tuple<string,int,int,int>>();
                foreach(var name in files.Keys.Where(k=>k.StartsWith(path)).Select(k=>k.Substring(path.Length).Split('/')).GroupBy(k=>k[0]).Select(g=>Tuple.Create(g.Key,g.First().Length>1))) {
                    byte[] data=name.Item2?folder(path+name.Item1+"/"):files[path+name.Item1];
                    entries.Add(Tuple.Create(name.Item1,next(),data.Length,name.Item2?16:0));body.AddRange(Fill(data,2048));
                }
                return table(entries);
            };
            byte[] root=folder("");Check(root.Length==2048,"Test image: root folder");
            return Pack(new byte[32*2048],Magic,33,2048,new byte[2048-20-8-20],Magic,root,body.ToArray());
        }
        // An image that starts `start` bytes into the stream, as in a full copy of a disc.
        sealed class Shifted:Stream {
            readonly byte[] data;readonly long start;long at;
            internal Shifted(byte[] data,long start){this.data=data;this.start=start;}
            public override bool CanRead{get{return true;}} public override bool CanSeek{get{return true;}} public override bool CanWrite{get{return false;}}
            public override long Length{get{return start+data.Length;}} public override long Position{get{return at;}set{at=value;}}
            public override int Read(byte[] b,int offset,int count){int n=(int)Math.Min(count,Length-at);for(int i=0;i<n;i++,at++)b[offset+i]=at<start?(byte)0:data[at-start];return Math.Max(0,n);}
            public override long Seek(long o,SeekOrigin w){throw new NotSupportedException();} public override void SetLength(long v){throw new NotSupportedException();}
            public override void Write(byte[] b,int o,int c){throw new NotSupportedException();} public override void Flush(){}
        }
        // SHA-256 of the lines "<path> <SHA-256 of the content>\n" of a set of files, sorted by path; .sz files count unpacked.
        static string MadeUpHash(string extra) {
            var lines=new[]{"Stage","Scripts"}.SelectMany(f=>Directory.GetFiles(Path.Combine(extra,f),"*",SearchOption.AllDirectories)).Select(p=>new{Name=p.Substring(extra.Length+1).Replace('\\','/'),Data=File.ReadAllBytes(p)})
                .Where(f=>!f.Name.StartsWith("Stage/")||Char.IsDigit(f.Name[6])).OrderBy(f=>f.Name,StringComparer.Ordinal).Select(f=>f.Name+" "+Sha(f.Name.EndsWith(".sz")?Zlib.Decompress(f.Data):f.Data)+"\n");
            return Sha(Encoding.ASCII.GetBytes(String.Concat(lines)));
        }

        // An ISO 9660 image with these files and folders (data: null) in its root, as PlayStation 2, PSP and PC discs are.
        static byte[] OtherDisc(string system,params KeyValuePair<string,byte[]>[] files) {
            Func<uint,byte[]> both=v=>BitConverter.GetBytes(v).Concat(BitConverter.GetBytes(v).Reverse()).ToArray();
            Func<string,uint,uint,bool,byte[]> record=(name,at,size,folder)=>{
                int length=33+name.Length+(33+name.Length)%2;var r=new byte[length];r[0]=(byte)length;both(at).CopyTo(r,2);both(size).CopyTo(r,10);r[25]=(byte)(folder?2:0);r[32]=(byte)name.Length;Encoding.ASCII.GetBytes(name).CopyTo(r,33);return r;};
            uint next=19;var root=record("\0",18,2048,true).Concat(record("\x01",18,2048,true)).ToList();var body=new List<byte>();
            foreach(var f in files){byte[] data=f.Value??new byte[2048];root.AddRange(record(f.Key,next,(uint)data.Length,f.Value==null));body.AddRange(data);body.AddRange(new byte[(2048-data.Length%2048)%2048]);next=19+(uint)body.Count/2048;}
            var head=new byte[2048];head[0]=1;Encoding.ASCII.GetBytes("CD001\x01").CopyTo(head,1);Encoding.ASCII.GetBytes(system.PadRight(32)).CopyTo(head,8);record("\0",18,2048,true).CopyTo(head,156);
            return new byte[16*2048].Concat(head).Concat(new byte[2048]).Concat(root).Concat(new byte[2048-root.Count]).Concat(body).Concat(new byte[40*2048]).ToArray();
        }
        static KeyValuePair<string,byte[]> On(string name,byte[] data){return new KeyValuePair<string,byte[]>(name,data);}
        // What players pick by mistake, in both boxes: PlayStation versions, packed files, folders of other copies.
        static void OtherCopies(string root) {
            string at=Path.Combine(root,"other.iso");byte[] text=Encoding.ASCII.GetBytes("BOOT2 = cdrom0:\\SLES_000.00;1\r\n");
            Action<byte[],string,string> told=(data,c2c,outrun2)=>{
                File.WriteAllBytes(at,data);string a=Or2Courses.CheckSource(at),b=Or2XboxCourses.CheckSource(at);
                Check(a==c2c&&b==outrun2,"Another copy: "+a+" / "+b);
            };
            byte[] ps2=OtherDisc("PLAYSTATION",On("SYSTEM.CNF;1",text)),pc=OtherDisc("",On("AUTORUN.INF;1",text),On("SETUP.EXE;1",new byte[3000]));
            told(ps2,XboxImage.PlayStationC2c,XboxImage.PlayStationOutRun2);
            told(OtherDisc("",On("DATA",null),On("SYSTEM.CNF;1",text)),XboxImage.PlayStationC2c,XboxImage.PlayStationOutRun2);
            told(OtherDisc("PSP GAME",On("UMD_DATA.BIN;1",text)),XboxImage.PlayStationC2c,XboxImage.PlayStationOutRun2);
            told(OtherDisc("",On("PSP_GAME",null)),XboxImage.PlayStationC2c,XboxImage.PlayStationOutRun2);
            foreach(int skip in new[]{16,24}) {  // (a CD image with whole sectors)
                var raw=new byte[ps2.Length/2048*2352];for(int i=0;i<ps2.Length/2048;i++)Buffer.BlockCopy(ps2,i*2048,raw,i*2352+skip,2048);
                told(raw,XboxImage.PlayStationC2c,XboxImage.PlayStationOutRun2);
            }
            foreach(string first in new[]{"PK\x03\x04","7z\xBC\xAF\x27\x1C","Rar!\x1A\x07","CISO","ZISO","CCIM","MComprHD"})
                told(first.Select(c=>(byte)c).Concat(Pattern(200000,3)).ToArray(),XboxImage.Packed,XboxImage.Packed);
            // A PC setup disc, the game's own package, and discs that are cut off or whose root folder is nonsense.
            told(pc,XboxImage.NotAC2cImage,XboxImage.NotAnImage);told(Encoding.ASCII.GetBytes("LIVE").Concat(Pattern(200000,4)).ToArray(),XboxImage.NotAC2cImage,XboxImage.NotAnImage);
            told(pc.Take(17*2048).ToArray(),XboxImage.NotAC2cImage,XboxImage.NotAnImage);told(pc.Take(16*2048+9).ToArray(),XboxImage.NotAC2cImage,XboxImage.NotAnImage);told(new byte[3],XboxImage.NotAC2cImage,XboxImage.NotAnImage);
            var random=new Random(4);for(int i=0;i<300;i++){byte[] bad=(byte[])pc.Clone();for(int k=0;k<6;k++)bad[(k<2?16*2048+156:18*2048)+random.Next(k<2?34:200)]=(byte)random.Next(256);told(bad,XboxImage.NotAC2cImage,XboxImage.NotAnImage);}
            File.Delete(at);
            // Folders: an unpacked Xbox disc has the PC version's folder names but other models.
            string folder=Path.Combine(root,"other");Action<string> put=name=>{string p=Path.Combine(folder,name);Directory.CreateDirectory(Path.GetDirectoryName(p));File.WriteAllText(p,"x");};
            MakeSource(folder,"a");Check(Or2Courses.CheckSource(folder)==null&&Or2Courses.IsFolder(folder),"Good folder");
            put("default.xbe");Check(Or2Courses.CheckSource(folder).StartsWith("This folder was unpacked from an Xbox disc."),"Unpacked Xbox disc: "+Or2Courses.CheckSource(folder));
            Directory.Delete(folder,true);put("SYSTEM.CNF");Check(Or2Courses.CheckSource(folder)==XboxImage.PlayStationC2c&&!Or2Courses.IsFolder(folder),"Folder from a PlayStation 2 disc");
            Directory.Delete(folder,true);put(Path.Combine("PSP_GAME","PARAM.SFO"));Check(Or2Courses.CheckSource(folder)==XboxImage.PlayStationC2c,"Folder from a PSP disc");Directory.Delete(folder,true);
            Console.WriteLine("PASS: PlayStation 2 and PSP versions, packed files and unpacked Xbox discs are named, in both boxes");
        }

        // The disc image and the converter on their own.
        static void XboxFiles(string root) {
            var files=MadeUpFiles("a");byte[] image=MadeUpImage(files);string iso=Path.Combine(root,"OutRun 2 #1 \u00e9.iso"),loose=Path.Combine(root,"xbox-files");
            File.WriteAllBytes(iso,image);Directory.CreateDirectory(loose);foreach(var f in files)File.WriteAllBytes(Path.Combine(loose,f.Key),f.Value);
            foreach(long start in new[]{0L,0x18300000L})using(var disc=new XboxImage(new Shifted(image,start)))
                foreach(var f in files)Check(disc.Has(f.Key)&&disc.Whole(f.Key)&&disc.Read(f.Key).SequenceEqual(f.Value),"Read wrong from the image at "+start+": "+f.Key);
            Fails(()=>new XboxImage(new Shifted(image,0x18300800)),"An image at an unknown place accepted");
            Check(Or2XboxCourses.CheckSource(iso)==null,"Good image refused: "+Or2XboxCourses.CheckSource(iso));

            string output=Path.Combine(root,"converted");var result=Or2XboxCourses.ConvertImage(iso,output,null,Go);
            Check(result.Errors.Count==0&&result.Written.Count==67,"Converted "+result.Written.Count+" files; "+String.Join("; ",result.Errors));
            Check(MadeUpHash(output)==MadeUpSha,"Converted files differ from make_set.py: "+MadeUpHash(output));
            Console.WriteLine("PASS: disc image read at both places; converted files match make_set.py");

            // Wrong and damaged files.
            string wrong=Path.Combine(root,"wrong.iso");
            Action<byte[],string> refused=(data,text)=>{File.WriteAllBytes(wrong,data);string told=Or2XboxCourses.CheckSource(wrong);Check(told!=null&&told.Contains(text),"Expected \""+text+"\", got: "+told);Fails(()=>Or2XboxCourses.ConvertImage(wrong,Path.Combine(root,"never"),null,Go),"Converted a refused image");};
            refused(new byte[0],"isn't an Xbox disc image");refused(Pattern(200000,5),"isn't an Xbox disc image");refused(MadeUpImage(files,"video"),"isn't an OutRun 2 disc image");
            refused(MadeUpImage(files.Where(f=>f.Key.EndsWith(".BIN")||f.Key=="default.xbe").ToDictionary(f=>f.Key,f=>f.Value)),"Missing: CS_CS_6A_SMT.GZ and 62 more");
            refused(MadeUpImage(files.Where(f=>f.Key!="CS_ENV_7C_SIN.GZ").ToDictionary(f=>f.Key,f=>f.Value)),"Missing: CS_ENV_7C_SIN.GZ.");
            foreach(int part in new[]{2,4,20})refused(image.Take(image.Length-image.Length/part).ToArray(),"cut off");
            Check(Or2XboxCourses.CheckSource(null)!=null&&Or2XboxCourses.CheckSource(root)!=null,"No file accepted");
            Check(!Directory.Exists(Path.Combine(root,"never")),"A refused image left files");
            // One damaged file: named, and nothing of its stage is written.
            Action<string,byte[],string> damaged=(name,data,text)=>{
                var other=new Dictionary<string,byte[]>(files);other[name]=data;File.WriteAllBytes(wrong,MadeUpImage(other));output=Path.Combine(root,"damaged-"+Guid.NewGuid().ToString("N"));
                var r=Or2XboxCourses.ConvertImage(wrong,output,null,Go);Check(r.Errors.Count>0&&r.Errors[0].ToString().StartsWith(name+": ")&&r.Errors[0].Message.Contains(text),"Damaged "+name+": "+String.Join("; ",r.Errors));
                if(name.Contains("_6C_"))Check(r.Errors.Count==1&&!Directory.Exists(Path.Combine(output,"Stage","6C"))&&Directory.Exists(Path.Combine(output,"Stage","6D")),"Files of a refused stage written");
                if(Directory.Exists(output))Directory.Delete(output,true);
            };
            byte[] model=XboxModel(),zipped=files["CS_CS_6C_SMT.GZ"];
            damaged("CS_CS_6C_SMT.GZ",zipped.Take(zipped.Length-40).ToArray(),"");byte[] crc=(byte[])zipped.Clone();crc[crc.Length-6]^=1;damaged("CS_CS_6C_SMT.GZ",crc,"");
            byte[] sum=(byte[])files["MAYA_SPL_6C_BIN.GZ"].Clone();sum[sum.Length-1]^=1;damaged("MAYA_SPL_6C_BIN.GZ",sum,"damaged");
            damaged("CS_ENV_6C_SMT.GZ",GameZip(Model(),false),"does not match");damaged("CS_ENV_6C_SIN.GZ",GameZip(Visibility(2),false),"has 1 objects, the model 2");damaged("CS_ENV_6C_SIN.GZ",GameZip(Visibility(2,2),false),"names node 1 of 1");
            damaged("COLI_CS_6C_BIN.GZ",GameZip(Collision().Take(300).ToArray(),false),"outside the file");damaged("SCRIPTDATA.BIN",new byte[100],"is missing");damaged("SCRIPTDATA.BIN",Pattern(100,1),"");
            // (The course files need three files, so an error in any of them is reported for SCRIPTDATA.BIN.)
            foreach(string name in new[]{"CSCDATA.BIN","default.xbe"}) {
                var other=new Dictionary<string,byte[]>(files);other[name]=new byte[4000];File.WriteAllBytes(wrong,MadeUpImage(other));
                var r=Or2XboxCourses.ConvertImage(wrong,Path.Combine(root,"damaged"),null,Go);Check(r.Errors.Count==2&&r.Errors.All(e=>e.Message.Contains(name)),"Damaged "+name+": "+String.Join("; ",r.Errors));Directory.Delete(Path.Combine(root,"damaged"),true);
            }
            // A start place that is no number (record 0 of CSCDATA.BIN begins behind the head and 9 offsets; word 55).
            {
                var other=new Dictionary<string,byte[]>(files);byte[] nan=(byte[])files["CSCDATA.BIN"].Clone();Pack(0xFF910A07u).CopyTo(nan,16+9*4+55*4);other["CSCDATA.BIN"]=nan;File.WriteAllBytes(wrong,MadeUpImage(other));
                var r=Or2XboxCourses.ConvertImage(wrong,Path.Combine(root,"damaged"),null,Go);Check(r.Errors.Count==1&&r.Errors[0].Message.Contains("not a number"),"Start place: "+String.Join("; ",r.Errors));Directory.Delete(Path.Combine(root,"damaged"),true);
            }
            // Any changed byte in a model is refused or stays harmless: never another kind of error, never an endless loop.
            var random=new Random(2);int no=0;int[] nodes;byte[] good=Or2XboxModel.Convert(model,out nodes);Check(nodes.SequenceEqual(new[]{2,1}),"Node counts wrong");
            for(int i=0;i<3000;i++) {
                byte[] bad=(byte[])(i%2==0?model:good).Clone();bad[random.Next(16,16+BitConverter.ToInt32(bad,8))]^=(byte)(1<<random.Next(8));
                try{if(i%2==0)Or2XboxModel.Convert(bad,out nodes);else new Or2ModelCheck(bad).Run();}catch(InvalidDataException){no++;}
            }
            Check(no>600,"Only "+no+" of 3000 damaged models refused");
            File.Delete(wrong);Console.WriteLine("PASS: wrong, incomplete, cut-off and damaged images and files refused by name");
        }

        // OutRun 2 from the Xbox version: the disc image, the converter, and changing between the two versions.
        static void C2cDisc(string root,PortableGame game,string c2c) {
            var files=C2cFiles("a");byte[] image=C2cImage(files);string iso=Path.Combine(root,"Coast 2 Coast #1 \u00e9.iso"),wrong=Path.Combine(root,"wrong.iso"),pc=Path.Combine(game.Resources,"pc-settings.toml");
            File.WriteAllBytes(iso,image);string kept=Sha(image)+File.GetLastWriteTimeUtc(iso).Ticks;File.WriteAllBytes(Path.Combine(root,"c2c-model.bin"),XboxModel(true));
            foreach(long start in new[]{0L,0x18300000L})using(var disc=new XboxImage(new Shifted(image,start),true)) {
                foreach(var f in files.Where(f=>f.Key.StartsWith("Stage/")))Check(disc.Has(f.Key.ToUpperInvariant())&&disc.Whole(f.Key)&&disc.Read(f.Key).SequenceEqual(f.Value),"Read wrong from the image at "+start+": "+f.Key);
                Check(!disc.Has("default.xbe")&&!disc.Has("Sound/00.wma"),"More than the stages listed");
            }
            int[] nodes;byte[] converted=Or2XboxModel.Convert(XboxModel(true),out nodes);File.WriteAllBytes(Path.Combine(root,"c2c-model-converted.bin"),converted);string sha=Sha(converted);Check(sha==C2cModelSha&&nodes.SequenceEqual(new[]{2,1}),"Converted model differs from c2c_xbox.py: "+sha);
            Check(Or2Courses.CheckSource(iso)==null,"Good image refused: "+Or2Courses.CheckSource(iso));

            // Other discs, incomplete and cut-off images: refused with a text that says what to do.
            Action<byte[],string> refused=(data,text)=>{File.WriteAllBytes(wrong,data);string told=Or2Courses.CheckSource(wrong);Check(told!=null&&told.Contains(text),"Expected \""+text+"\", got: "+told);Fails(()=>game.ImportExtraCourses(wrong,Quiet,Go),"Imported a refused image");};
            string before=Snapshot(game.Resources);
            refused(new byte[0],"isn't an Xbox disc image");refused(Pattern(200000,5),"isn't an Xbox disc image");refused(MadeUpImage(MadeUpFiles("a")),"This is an OutRun 2 disc image");
            refused(C2cImage(files.Where(f=>!f.Key.StartsWith("Stage/")).ToDictionary(f=>f.Key,f=>f.Value)),"isn't a Coast 2 Coast disc image");
            refused(C2cImage(files.Where(f=>!f.Key.EndsWith("maya_spl_METR_bin.sz")).ToDictionary(f=>f.Key,f=>f.Value)),"Missing: Stage\\METR\\maya_spl_METR_bin.sz.");
            refused(C2cImage(files.Where(f=>!f.Key.StartsWith("Stage/TULI/")).ToDictionary(f=>f.Key,f=>f.Value)),"and 11 more");
            foreach(int part in new[]{2,4,20})refused(image.Take(image.Length-image.Length/part).ToArray(),"cut off");
            string other=Or2XboxCourses.CheckSource(iso);Check(other!=null&&other.Contains("This is a Coast 2 Coast disc image"),"Coast 2 Coast for Scud Race: "+other);
            Unchanged(game,before,"Refused images");
            // Any changed byte in a model is refused or stays harmless.
            var random=new Random(3);int no=0;byte[] model=XboxModel(true);
            for(int i=0;i<2000;i++){byte[] bad=(byte[])model.Clone();bad[random.Next(16,16+BitConverter.ToInt32(bad,8))]^=(byte)(1<<random.Next(8));try{Or2XboxModel.Convert(bad,out nodes);}catch(InvalidDataException){no++;}}
            Check(no>400,"Only "+no+" of 2000 damaged models refused");
            Console.WriteLine("PASS: Coast 2 Coast disc image read at both places; model matches c2c_xbox.py; wrong and damaged ones refused");

            // From nothing, then PC > disc > PC: one set and one setting at a time, and a failed change leaves the old ones.
            Action<string,string> change=(from,what)=>{
                string was=Snapshot(game.Resources);
                foreach(int n in new[]{1,8,33,49}) {
                    game.AfterMoveForTest=i=>{if(i==n)throw new IOException("Injected");};Check(Fails(()=>game.ImportExtraCourses(from,Quiet,Go),"Failure not surfaced").Message=="Injected",what+" has fewer than "+n+" moves");Unchanged(game,was,what+", failure "+n);
                }
                game.AfterMoveForTest=null;
                foreach(int percent in new[]{0,40,95}){var stop=new CancellationTokenSource();Check(Fails(()=>game.ImportExtraCourses(from,(p,s)=>{if(p>=percent)stop.Cancel();},stop.Token),"Cancel ignored") is OperationCanceledException,"Cancel");Unchanged(game,was,what+", cancel at "+percent);}
                Check(game.ImportExtraCourses(from,Quiet,Go).Written.Count==All&&game.ExtraCoursesInstalled()==All,what+": "+game.ExtraCoursesInstalled()+" files listed");
                Check(game.ExtraC2cFolder==from&&File.ReadAllText(pc).Split('\n').Count(l=>l.StartsWith("extra_c2c_folder"))==1,what+": setting "+game.ExtraC2cFolder);
                foreach(string code in ExtraSet.OutRun2.Codes)Check(Directory.GetFiles(Path.Combine(game.ExtraPath,"Stage",code)).Length==12,what+": files of another version in "+code);
                Check(Sha(Zlib.Decompress(File.ReadAllBytes(Path.Combine(game.ExtraPath,"Stage","LAKE","cs_CS_LAKE_smt.sz"))))==(from==iso?C2cModelSha:ConvertedSha),what+": wrong model");
            };
            game.RemoveExtraCourses();change(iso,"Disc");game.RemoveExtraCourses();Check(!game.ExtraCoursesPresent()&&game.ExtraC2cFolder==null,"Remove after the disc");
            change(c2c,"PC folder");change(iso,"PC to disc");change(c2c,"Disc to PC");
            files["Stage/FORE/coli_CS_FORE_bin.sz"]=files["Stage/FORE/coli_CS_FORE_bin.sz"].Take(12).ToArray();File.WriteAllBytes(wrong,C2cImage(files));before=Snapshot(game.Resources);
            Check(Fails(()=>game.ImportExtraCourses(wrong,Quiet,Go),"Damaged file accepted").Message.Contains("coli_CS_FORE_bin.sz"),"Damaged file not named");Unchanged(game,before,"Damaged file");
            File.Delete(wrong);game.RemoveExtraCourses();Check(Sha(File.ReadAllBytes(iso))+File.GetLastWriteTimeUtc(iso).Ticks==kept,"The player's image changed");
            Console.WriteLine("PASS: added from the disc; changed from PC to disc and back; failed changes keep the old courses");
        }

        // What an import made before there were courses in reverse looks like.
        static void AsBefore(PortableGame game) {
            foreach(var set in new[]{ExtraSet.OutRun2Reverse,ExtraSet.OriginalReverse})foreach(string part in set.Parts){string path=Path.Combine(game.ExtraPath,part);if(File.Exists(path))File.Delete(path);else if(Directory.Exists(path))Directory.Delete(path,true);}
        }
        // The courses in reverse that come with the OutRun 2 ones: from whole copies, copies without them or with some, damaged ones,
        // and into a game that has the OutRun 2 courses from before.
        static void Reverse(string root) {
            var game=new PortableGame(Path.Combine(root,"reverse")){ReadyForTest=true};string extra=game.ExtraPath,pc=Path.Combine(game.Resources,"pc-settings.toml");
            Directory.CreateDirectory(Path.Combine(extra,"Stage","OTHER_R"));File.WriteAllText(Path.Combine(extra,"Stage","OTHER_R","x.sz"),"another set");File.WriteAllText(pc,"outrun_hud = 1\n");
            const string lost="obj_course_obj_cs_PALM_R_pmt.sz",lostName=@"Stage\PALM_R\obj_course_obj_cs_palm_r_pmt.sz",none="This copy doesn't have the courses in reverse.",some="This copy doesn't have all courses in reverse. Missing or damaged: ",again="Add your copy again to get the courses in reverse.";
            var disc=C2cFiles("b");string folder=Path.Combine(root,"whole"),noFolder=Path.Combine(root,"no-reverse"),someFolder=Path.Combine(root,"some-reverse"),iso=Path.Combine(root,"whole.iso"),noIso=Path.Combine(root,"no-reverse.iso"),someIso=Path.Combine(root,"some-reverse.iso"),problem=null;
            MakeSource(folder,"b");MakeSource(noFolder,"b",false);MakeSource(someFolder,"b");File.Delete(Path.Combine(someFolder,"Stage","PALM_R",lost));
            File.WriteAllBytes(iso,C2cImage(disc));File.WriteAllBytes(noIso,C2cImage(disc.Where(f=>!f.Key.Contains("_R/")).ToDictionary(f=>f.Key,f=>f.Value)));File.WriteAllBytes(someIso,C2cImage(disc.Where(f=>!f.Key.EndsWith("/"+lost)).ToDictionary(f=>f.Key,f=>f.Value)));
            Func<string,string> text=name=>File.ReadAllText(Path.Combine(extra,name));
            Func<string[]> lists=()=>Directory.GetFiles(extra,"*-manifest.txt").Select(Path.GetFileName).OrderBy(n=>n,StringComparer.Ordinal).ToArray();
            string normal=null;
            foreach(bool image in new[]{false,true}) {
                string whole=image?iso:folder,without=image?noIso:noFolder,part=image?someIso:someFolder,what=image?"Disc: ":"Folder: ";
                Check(Or2Courses.CheckSource(whole)==null&&Or2Courses.ReverseIn(whole,out problem)==2&&problem==null&&Or2Courses.SizeMb(0)==65&&Or2Courses.SizeMb(1)==130&&Or2Courses.SizeMb(2)==190,what+"whole copy");
                Check(Or2Courses.CheckSource(without)==null&&Or2Courses.ReverseIn(without,out problem)==0&&problem==none,what+"copy without reverse: "+problem);
                Check(Or2Courses.CheckSource(part)==null&&Or2Courses.ReverseIn(part,out problem)==1&&problem==some+lostName+".",what+"copy with some: "+problem);
                // Without: the normal courses as they always were. Then whole, with the normal ones byte for byte the same.
                var r=game.ImportExtraCourses(without,Quiet,Go);Check(r.Written.Count==Normal&&r.Errors.Count==0&&r.ReverseProblem==none&&game.ExtraCoursesInstalled()==Normal&&game.ReverseMissing()==none&&lists().SequenceEqual(new[]{"or2-manifest.txt"}),what+"without reverse");
                normal=text("or2-manifest.txt");Check(normal.StartsWith("OutRun2 C2C import v1\nStage/ALPI/"),what+"normal list");
                r=game.ImportExtraCourses(whole,Quiet,Go);Check(r.Written.Count==All&&r.ReverseProblem==null&&game.ExtraCoursesInstalled()==All&&game.ReverseMissing()==null&&text("or2-manifest.txt")==normal,what+"whole copy added");
                Check(text("or2-reverse-manifest.txt").StartsWith("OutRun2 C2C reverse import v1\nStage/ALPI_R/")&&text("original-reverse-manifest.txt").StartsWith("OutRun Online C2C reverse import v1\nStage/ALAS_R/")&&lists().Length==3,what+"lists in reverse");
                // Just the files the game opens, by the names it opens them with.
                foreach(var set in new[]{ExtraSet.OutRun2Reverse,ExtraSet.OriginalReverse})foreach(string code in set.Codes) {
                    var names=Directory.GetFiles(Path.Combine(extra,"Stage",code)).Select(Path.GetFileName).OrderBy(n=>n,StringComparer.Ordinal);
                    Check(names.SequenceEqual(ReverseNames.Take(set==ExtraSet.OutRun2Reverse?11:10).Select(n=>n.Replace("#",code).Replace("~",code.ToLowerInvariant()).Replace("_pmt","_smt")+".sz").OrderBy(n=>n,StringComparer.Ordinal)),what+"files of "+code+": "+String.Join(" ",names));
                }
                Check(Sha(Zlib.Decompress(File.ReadAllBytes(Path.Combine(extra,"Stage","EAST_R","cs_CS_EAST_R_smt.sz"))))==(image?C2cModelSha:ConvertedSha)&&Encoding.ASCII.GetString(Zlib.Decompress(File.ReadAllBytes(Path.Combine(extra,"Stage","LAKE_R","oso_cs_lake_r.sz"))))=="bLAKE_Roso_cs_~",what+"contents in reverse");
                // A copy that has less takes the others away, in the same step: cut off or cancelled, everything stays.
                string before=Snapshot(game.Resources);
                foreach(int n in new[]{1,17,18,19,49}){game.AfterMoveForTest=i=>{if(i==n)throw new IOException("Injected");};Check(Fails(()=>game.ImportExtraCourses(without,Quiet,Go),"Failure not surfaced").Message=="Injected",what+"fewer than "+n+" moves");Unchanged(game,before,what+"less, failure "+n);}
                game.AfterMoveForTest=null;
                foreach(int percent in new[]{45,95}){var stop=new CancellationTokenSource();Check(Fails(()=>game.ImportExtraCourses(part,(p,s)=>{if(p>=percent)stop.Cancel();},stop.Token),"Cancel ignored") is OperationCanceledException,"Cancel");Unchanged(game,before,what+"cancel at "+percent);}
                r=game.ImportExtraCourses(part,Quiet,Go);Check(r.ReverseProblem==some+lostName+"."&&game.ExtraCoursesInstalled()==Normal+OriginalReverse&&game.ReverseMissing()==some+lostName+"."&&lists().SequenceEqual(new[]{"or2-manifest.txt","original-reverse-manifest.txt"})&&!Directory.Exists(Path.Combine(extra,"Stage","LAKE_R")),what+"some in reverse: "+r.ReverseProblem);
                // An import from before: everything it had goes on; the same copy brings them without being chosen again.
                game.ImportExtraCourses(whole,Quiet,Go);AsBefore(game);
                Check(game.ExtraCoursesInstalled()==Normal&&game.ExtraCoursesPresent()&&game.ReverseMissing()==again&&text("or2-manifest.txt")==normal,what+"older import: "+game.ReverseMissing());
                if(image)File.Move(whole,whole+".away");else Directory.Move(whole,whole+".away");
                Check(game.ReverseMissing()==again&&game.ExtraCoursesInstalled()==Normal,what+"older import, copy moved: "+game.ReverseMissing());
                if(image)File.Move(whole+".away",whole);else Directory.Move(whole+".away",whole);
                game.ImportExtraCourses(game.ExtraC2cFolder,Quiet,Go);Check(game.ExtraCoursesInstalled()==All&&game.ReverseMissing()==null,what+"older import added again");
                // A converted file in reverse that is lost only takes its set out.
                string gone=Path.Combine(extra,"Stage","NEWY_R","oso_cs_newy_r.sz");File.Delete(gone);Check(game.ExtraCoursesInstalled()==Normal+Or2Reverse&&game.ReverseMissing()==again,what+"lost file");
                game.ImportExtraCourses(whole,Quiet,Go);
            }
            Console.WriteLine("PASS: courses in reverse added with the others, left out when the copy doesn't have them, and brought to an older import");

            // A damaged file in reverse leaves out its set, named; the others are added. In the folder and on the disc, a model and another file.
            foreach(var bad in new[]{Tuple.Create("Stage/GHOS_R/coli_CS_GHOS_R_bin.sz",Normal+OriginalReverse),Tuple.Create("Stage/MAYA_R/cs_ENV_MAYA_R_pmt.sz",Normal+Or2Reverse)}) {
                string path=Path.Combine(folder,bad.Item1);byte[] whole=File.ReadAllBytes(path),cut=whole.Take(whole.Length-5).ToArray();File.WriteAllBytes(path,cut);
                var other=new Dictionary<string,byte[]>(disc);other[bad.Item1]=cut;string wrong=Path.Combine(root,"wrong.iso");File.WriteAllBytes(wrong,C2cImage(other));
                foreach(string copy in new[]{folder,wrong}) {
                    var r=game.ImportExtraCourses(copy,Quiet,Go);Check(r.Errors.Count==0&&r.ReverseProblem==some+bad.Item1.Replace('/','\\')+"."&&r.Written.Count==bad.Item2&&game.ExtraCoursesInstalled()==bad.Item2,"Damaged in reverse: "+r.ReverseProblem+", "+game.ExtraCoursesInstalled());
                    Check(!r.Without.Any(s=>s.Parts.Any(p=>File.Exists(Path.Combine(extra,p))||Directory.Exists(Path.Combine(extra,p)))),"Something of a set that was left out");
                }
                // (And one in each set.)
                File.WriteAllBytes(Path.Combine(folder,"Stage","CAPE_R","oso_dyn_cs_CAPE_R_bin.sz"),new byte[9]);File.WriteAllBytes(Path.Combine(folder,"Stage","EAST_R","cs_CS_EAST_R_bin.sz"),new byte[0]);
                var both=game.ImportExtraCourses(folder,Quiet,Go);Check(both.Written.Count==Normal&&both.ReverseProblem.StartsWith(some)&&game.ExtraCoursesInstalled()==Normal&&lists().SequenceEqual(new[]{"or2-manifest.txt"}),"Damaged in both: "+both.ReverseProblem);
                Directory.Delete(folder,true);MakeSource(folder,"b");File.Delete(wrong);
            }
            Console.WriteLine("PASS: a damaged file in reverse doesn't stop the others");

            // A swap cut off by a crash, with one folder in reverse moved away and one new one in place; other targets are refused.
            game.ImportExtraCourses(folder,Quiet,Go);string kept=Snapshot(game.Resources),id=".import-"+Guid.NewGuid().ToString("N"),stage=Path.Combine(game.Resources,id),journal=Path.Combine(game.Resources,".import-journal.json");
            Directory.CreateDirectory(Path.Combine(stage,"backup"));Directory.Move(Path.Combine(extra,"Stage","PALM_R"),Path.Combine(stage,"backup","0"));Directory.CreateDirectory(Path.Combine(extra,"Stage","PALM_R"));File.WriteAllText(Path.Combine(extra,"Stage","PALM_R","new.sz"),"new");
            File.Move(Path.Combine(extra,"original-reverse-manifest.txt"),Path.Combine(stage,"backup","1"));
            game.WriteJson(journal,new ImportJournal{stage=id,moves=new List<ImportMove>{new ImportMove{source="extra/Stage/PALM_R",target="extra/Stage/PALM_R",backup="backup/0",existed=true},
                new ImportMove{target="extra/original-reverse-manifest.txt",backup="backup/1",existed=true},new ImportMove{source="extra/or2-reverse-manifest.txt",target="extra/or2-reverse-manifest.txt",backup="backup/2",existed=true}}});
            game.Recover();Unchanged(game,kept,"Recovery in reverse");Check(!File.Exists(journal),"Journal left behind");
            foreach(string target in new[]{"extra/Stage/PALM_X","extra/Stage/PALM_R/x.sz","extra/Stage/_R","extra/or2-reverse-manifest.txt.bak","extra/-reverse-manifest.txt"}) {
                game.WriteJson(journal,new ImportJournal{stage=id,moves=new List<ImportMove>{new ImportMove{target=target,backup="backup/0",existed=false}}});Fails(()=>game.Recover(),"Journal target accepted: "+target);File.Delete(journal);Unchanged(game,kept,"Journal target "+target);
            }
            // Remove takes all three sets, also when only those in reverse are left; what isn't theirs stays.
            foreach(int n in new[]{1,2,17,49}){game.AfterMoveForTest=i=>{if(i==n)throw new IOException("Injected");};Check(Fails(()=>game.RemoveExtraCourses(),"Failure not surfaced").Message=="Injected","Remove has fewer than "+n+" moves");Unchanged(game,kept,"Remove in reverse, failure "+n);}
            game.AfterMoveForTest=null;File.Delete(Path.Combine(extra,"or2-manifest.txt"));foreach(string code in ExtraSet.OutRun2.Codes)Directory.Delete(Path.Combine(extra,"Stage",code),true);
            Check(game.ExtraCoursesPresent()&&game.ExtraCoursesInstalled()==-1,"Only those in reverse left");game.RemoveExtraCourses();
            Check(!game.ExtraCoursesPresent()&&lists().Length==0&&Directory.GetFileSystemEntries(Path.Combine(extra,"Stage")).Length==1&&File.ReadAllText(Path.Combine(extra,"Stage","OTHER_R","x.sz"))=="another set"&&File.ReadAllText(pc)=="outrun_hud = 1\n","Remove in reverse");
            foreach(string path in new[]{iso,noIso,someIso})File.Delete(path);Directory.Delete(folder,true);
            Console.WriteLine("PASS: courses in reverse: recovery after a crash, and remove");
        }

        // Add and Remove, next to an OutRun 2 set that must not change.
        static void XboxImport(string root,PortableGame game,string c2c) {
            string iso=Path.Combine(root,"OutRun 2 #1 \u00e9.iso"),extra=game.ExtraPath,pc=Path.Combine(game.Resources,"pc-settings.toml");
            game.ImportExtraCourses(c2c,Quiet,Go);string image=Sha(File.ReadAllBytes(iso))+File.GetLastWriteTimeUtc(iso).Ticks;
            Func<string> or2=()=>Sha(File.ReadAllBytes(Path.Combine(extra,"or2-manifest.txt")))+game.ExtraCoursesInstalled()+game.ExtraC2cFolder+String.Concat(ExtraSet.OutRun2.Codes.Select(c=>Snapshot(Path.Combine(extra,"Stage",c),true)));
            string kept=or2(),before=Snapshot(game.Resources);
            Check(game.XboxCoursesInstalled()==-1&&!game.XboxCoursesPresent()&&game.ExtraOr2Image==null,"Empty state wrong");
            game.ReadyForTest=false;Fails(()=>game.ImportXboxCourses(iso,Quiet,Go),"Import accepted before the game is there");game.ReadyForTest=true;
            Action<string,string,int[]> failing=(from,what,moves)=>{
                foreach(int n in moves) {
                    game.AfterMoveForTest=i=>{if(i==n)throw new IOException("Injected");};
                    Check(Fails(()=>{if(from==null)game.RemoveXboxCourses();else game.ImportXboxCourses(from,Quiet,Go);},"Failure "+n+" not surfaced").Message=="Injected",what+" has fewer than "+n+" moves");Unchanged(game,before,what+", failure "+n);
                }
                game.AfterMoveForTest=null;
            };
            Action<string> cancelled=from=>{
                foreach(int percent in new[]{0,40,95}) {
                    var stop=new CancellationTokenSource();
                    var error=Fails(()=>game.ImportXboxCourses(from,(p,s)=>{if(p>=percent)stop.Cancel();},stop.Token),"Cancel ignored");Check(error is OperationCanceledException,"Cancel: "+error);Unchanged(game,before,"Cancel at "+percent);
                }
            };
            failing(iso,"First import",new[]{1,5,6,11,12});cancelled(iso);
            Fails(()=>game.ImportXboxCourses(Path.Combine(root,"none.iso"),Quiet,Go),"A missing file accepted");Fails(()=>game.ImportXboxCourses(c2c,Quiet,Go),"A folder accepted");Unchanged(game,before,"Wrong file");
            int last=0;game.ImportXboxCourses(iso,(p,s)=>{Check(p>=last,"Progress went back");last=p;},Go);
            Check(last==100&&game.XboxCoursesInstalled()==67&&game.XboxCoursesPresent(),"Listed "+game.XboxCoursesInstalled()+" files");
            Check(MadeUpHash(extra)==MadeUpSha,"Installed files differ");
            Check(File.ReadAllLines(Path.Combine(extra,"scud-manifest.txt"))[0]=="OutRun2 Xbox Scud Race v1"&&File.ReadAllLines(Path.Combine(extra,"daytona-manifest.txt"))[0]=="OutRun2 Xbox Daytona v1","Manifest header wrong");
            Check(game.ExtraOr2Image==iso&&File.ReadAllText(pc).Contains("extra_or2_image = \""+iso.Replace("\\","\\\\")+"\"\n"),"Image setting wrong: "+game.ExtraOr2Image);
            Check(or2()==kept,"The OutRun 2 set changed");
            Console.WriteLine("PASS: Scud Race and Daytona added next to OutRun 2; failed and cancelled imports change nothing");

            // Again from another image, over the first.
            var files=MadeUpFiles("b");string second=Path.Combine(root,"second.iso");File.WriteAllBytes(second,MadeUpImage(files));before=Snapshot(game.Resources);
            failing(second,"Second import",new[]{1,6,12});cancelled(second);
            files["SCN_ENV_SUN_7A_BIN.GZ"]=files["SCN_ENV_SUN_7A_BIN.GZ"].Take(12).ToArray();string bad=Path.Combine(root,"bad.iso");File.WriteAllBytes(bad,MadeUpImage(files));
            Check(Fails(()=>game.ImportXboxCourses(bad,Quiet,Go),"Damaged file accepted").Message.Contains("SCN_ENV_SUN_7A_BIN.GZ"),"Damaged file not named");Unchanged(game,before,"Damaged file");
            game.ImportXboxCourses(second,Quiet,Go);string settings=File.ReadAllText(pc);
            Check(game.ExtraOr2Image==second&&settings.Split('\n').Count(l=>l.StartsWith("extra_or2_image"))==1&&game.XboxCoursesInstalled()==67&&MadeUpHash(extra)!=MadeUpSha,"Second import wrong");Check(or2()==kept,"The OutRun 2 set changed");

            // The manifest check, and a swap cut off by a crash with one part moved away and one half in place.
            foreach(string part in new[]{"Scripts\\csc_data_daytona.bin","daytona-manifest.txt","Stage\\6D\\cs_CS_SNOW_smt.sz"}) {
                string path=Path.Combine(extra,part);File.Move(path,path+".away");Check(game.XboxCoursesInstalled()==-1&&game.XboxCoursesPresent()&&game.ExtraCoursesInstalled()==All,"Not noticed: "+part);File.Move(path+".away",path);
            }
            string list=Path.Combine(extra,"scud-manifest.txt"),text=File.ReadAllText(list);File.WriteAllText(list,text.Replace("Scripts/csc_data_scud.bin","Scripts/csc_data_daytona.bin"));Check(game.XboxCoursesInstalled()==-1,"The other set's file accepted");File.WriteAllText(list,text);
            before=Snapshot(game.Resources);string id=".import-"+Guid.NewGuid().ToString("N"),stage=Path.Combine(game.Resources,id),journal=Path.Combine(game.Resources,".import-journal.json");
            Directory.CreateDirectory(Path.Combine(stage,"backup"));Directory.CreateDirectory(Path.Combine(stage,"extra","Scripts"));File.WriteAllText(Path.Combine(stage,"extra","scud-manifest.txt"),"new");
            Directory.Move(Path.Combine(extra,"Stage","6A"),Path.Combine(stage,"backup","0"));Directory.CreateDirectory(Path.Combine(extra,"Stage","6A"));File.WriteAllText(Path.Combine(extra,"Stage","6A","new.sz"),"new");
            File.Move(Path.Combine(extra,"Scripts","csc_data_scud.bin"),Path.Combine(stage,"backup","1"));
            game.WriteJson(journal,new ImportJournal{stage=id,moves=new List<ImportMove>{new ImportMove{source="extra/Stage/6A",target="extra/Stage/6A",backup="backup/0",existed=true},
                new ImportMove{source="extra/Scripts/csc_data_scud.bin",target="extra/Scripts/csc_data_scud.bin",backup="backup/1",existed=true},new ImportMove{source="extra/scud-manifest.txt",target="extra/scud-manifest.txt",backup="backup/2",existed=true}}});
            Check(!game.Ready(),"Ready with an unfinished import");game.Recover();Unchanged(game,before,"Recovery");Check(!File.Exists(journal)&&or2()==kept,"Recovery left something");
            foreach(string target in new[]{"extra/Scripts","extra/Scripts/other.bin","extra/Scripts/../csc_data_scud.bin"}) {
                game.WriteJson(journal,new ImportJournal{stage=id,moves=new List<ImportMove>{new ImportMove{target=target,backup="backup/0",existed=false}}});Fails(()=>game.Recover(),"Journal target accepted: "+target);File.Delete(journal);Unchanged(game,before,"Journal target "+target);
            }
            Console.WriteLine("PASS: added again; manifest check; recovery after a crash");

            // Remove either set: the other stays.
            failing(null,"Remove",new[]{1,6,12});game.RemoveXboxCourses();
            Check(!game.XboxCoursesPresent()&&game.ExtraOr2Image==null&&!Directory.Exists(Path.Combine(extra,"Scripts"))&&File.ReadAllText(pc)==settings.Replace("extra_or2_image = \""+second.Replace("\\","\\\\")+"\"\n",""),"Remove left something, or changed other settings");
            Check(or2()==kept,"Remove changed the OutRun 2 set");before=Snapshot(game.Resources);game.RemoveXboxCourses();Unchanged(game,before,"Removing twice");
            game.ImportXboxCourses(iso,Quiet,Go);game.RemoveExtraCourses();
            Check(!game.ExtraCoursesPresent()&&game.ExtraC2cFolder==null&&game.XboxCoursesInstalled()==67&&game.ExtraOr2Image==iso&&MadeUpHash(extra)==MadeUpSha,"Removing OutRun 2 changed Scud Race and Daytona");
            game.RemoveXboxCourses();Check(!Directory.Exists(extra),"Empty extra folder left behind");
            Check(Sha(File.ReadAllBytes(iso))+File.GetLastWriteTimeUtc(iso).Ticks==image,"The player's image changed");
            Console.WriteLine("PASS: either set removed, the other kept");
        }

        // A name too long for its place: its middle goes, never its end.
        static void LongPlaces() {
            const string name="OutRun 2006 - Coast 2 Coast (USA, Europe) (En,Fr,De,Es,It).xiso.iso";
            foreach(int room in new[]{200,50,30,16}) {
                string text=CourseBox.Shorten(name,t=>t.Length<=room);
                Check(text.Length<=room&&text.EndsWith(".iso")&&text.StartsWith("OutRun")&&(room==200)==(text==name)&&text.Contains("\u2026")==(room<200),"Name in a place of "+room+": "+text);
            }
            Console.WriteLine("PASS: a long file name is shortened in the middle, not cut off");
        }
        // Every text in all five languages: nothing empty, the same places to fill in, and buttons named as they are labelled.
        static void Texts() {
            Func<string,string> places=t=>String.Join(",",System.Text.RegularExpressions.Regex.Matches(t,@"\{\d\}").Cast<System.Text.RegularExpressions.Match>().Select(m=>m.Value).OrderBy(v=>v));
            foreach(var row in ExtraTexts.Table) {
                Check(row.Value.Length==ExtraTexts.Columns.Length&&row.Value.All(t=>!String.IsNullOrWhiteSpace(t)&&t==t.Trim()),"A language is missing: "+row.Key);
                for(int i=0;i<row.Value.Length;i++) {
                    string text=row.Value[i],change=ExtraTexts.Table["Change"][i];
                    Check(places(text)==places(row.Key),"Other places to fill in: "+text);
                    Check(!row.Key.Contains("Use Change")||text.Contains(change),"The button's name in: "+text);
                    Check(text.EndsWith(".")==row.Key.EndsWith("."),"Another end: "+text);
                    foreach(string name in new[]{"OutRun 2006: Coast 2 Coast","Scud Race","Daytona USA 2","Stage","Scripts",".iso","65","30"})Check(!row.Key.Contains(name)||text.Contains(name),name+" is missing in: "+text);
                }
            }
            Check(ExtraTexts.In(3,"Close")=="Schlie\u00DFen"&&ExtraTexts.In(5,"Add again")=="A\u00F1adir de nuevo"&&ExtraTexts.In(1,"Close")=="Close"&&ExtraTexts.In(2,"Close")=="Close","Letters or languages");
            Check(ExtraTexts.In(3,"Not in the table")=="Not in the table"&&ExtraTexts.Missing.Remove("Not in the table"),"English when a text is missing");
            Console.WriteLine("PASS: "+ExtraTexts.Table.Count+" texts in five languages");
        }
        // The Extra courses window itself, invisible and without the focus: each game added, cancelled, changed and removed.
        static void Window(string root,PortableGame game,string c2c,int language,bool night) {
            LauncherLook.Forced=night;
            Func<string,string> say=t=>ExtraTexts.In(language,t),start=t=>ExtraTexts.In(language,t).Split('{')[0];string code=new[]{"","en","","de","fr","es","it"}[language]+(night?"-night":"-day");
            string iso=Path.Combine(root,"OutRun 2 #1 \u00e9.iso"),c2cDisc=Path.Combine(root,"Coast 2 Coast #1 \u00e9.iso");
            Application.EnableVisualStyles();WindowsFormsSynchronizationContext.AutoInstall=false;  // (DoEvents would take the context below away)
            using(var form=new ExtraCoursesForm(game,true,language){Opacity=0,ShowInTaskbar=false}) {
                float dpi;using(var g=form.CreateGraphics())dpi=g.DpiX;float wide=form.ClientSize.Width*96f/dpi,high=form.ClientSize.Height*96f/dpi;
                Console.WriteLine("Window "+code+": "+wide+" x "+high+" units");
                Check(wide==600&&high<=370&&form.Text==say("Extra courses"),"The window's size or title ("+code+": "+wide+" x "+high+" at 96 dpi, "+form.Text+")");
                form.Show();Application.DoEvents();SynchronizationContext.SetSynchronizationContext(new WindowsFormsSynchronizationContext());
                form.Confirm=text=>true;var boxes=form.Controls.OfType<CourseBox>().ToArray();var close=form.Controls.OfType<ArcadeButton>().Single();
                // (Test-ExtraCourses.ps1 -Pictures <folder>: the window in each state.)
                string pictures=Environment.GetEnvironmentVariable("OUTRUN_WINDOW_PICTURES");
                Action<string> picture=name=>{
                    var labels=form.Controls.OfType<Label>().Concat(boxes.SelectMany(b=>b.Controls.OfType<Label>())).Where(l=>l.Visible&&!(l is LookLabel)).ToArray();
                    // (8 less: a label breaks its lines some pixels earlier than MeasureText.)
                    foreach(var label in labels)
                        using(var g=label.CreateGraphics())Check(TextRenderer.MeasureText(g,label.Text,label.Font,new Size(label.ClientSize.Width-8,10000),TextFormatFlags.WordBreak).Height<=label.ClientSize.Height+1,"Text cut off ("+code+", "+name+"): "+label.Text);
                    foreach(var mark in boxes.SelectMany(b=>b.Controls.OfType<LookLabel>()).Where(l=>l.Visible)){mark.Refresh();Check(mark.Drawn+27<=mark.Width*96f/dpi,"Mark cut off ("+code+"): "+mark.Text);}
                    foreach(var b in form.Controls.OfType<ArcadeButton>().Concat(boxes.SelectMany(x=>x.Controls.OfType<ArcadeButton>())))
                        Check(TextRenderer.MeasureText(b.Text,b.Font).Width<=b.Width-10,"Button too narrow ("+code+"): "+b.Text);
                    // (Nothing in a card over anything else, and all of it inside.)
                    foreach(var box in boxes) {
                        var shownNow=box.Controls.Cast<Control>().Where(c=>c.Visible).ToArray();
                        foreach(var a in shownNow){Check(new Rectangle(Point.Empty,box.Size).Contains(a.Bounds),"Outside its card ("+code+", "+name+"): "+a.Text);foreach(var b in shownNow)if(a!=b&&!(a is Label&&b is Label))Check(!a.Bounds.IntersectsWith(b.Bounds),"Overlap ("+code+", "+name+"): "+a.Text+" / "+b.Text);}
                    }
                    Check(boxes[0].Bottom<boxes[1].Top&&boxes[1].Bottom<close.Top&&close.Bottom<form.ClientSize.Height,"The cards' places ("+code+", "+name+")");
                    if(!String.IsNullOrEmpty(pictures)){Application.DoEvents();using(var b=new Bitmap(form.Width,form.Height)){form.DrawToBitmap(b,new Rectangle(Point.Empty,b.Size));b.Save(Path.Combine(pictures,code+"-"+name+".png"));}}
                };
                // What a card shows: its texts, and its buttons.
                Func<CourseBox,string> shown=box=>String.Join(" | ",box.Controls.OfType<Label>().Where(l=>l.Visible&&l.Text.Length>0).Select(l=>l.Text));
                Func<CourseBox,string> buttons=box=>String.Join(",",box.Controls.OfType<ArcadeButton>().Where(b=>b.Visible).OrderBy(b=>b.Left).Select(b=>b.Text));
                Func<CourseBox,string,ArcadeButton> button=(box,text)=>box.Controls.OfType<ArcadeButton>().Single(b=>b.Visible&&b.Text==text);
                Action wait=()=>{var until=DateTime.UtcNow.AddSeconds(60);while(form.Busy&&DateTime.UtcNow<until){Application.DoEvents();Thread.Sleep(5);}Application.DoEvents();Check(!form.Busy,"The window didn't finish");};
                Action<CourseBox,string> choose=(box,path)=>{box.Choose(path);wait();};
                string added=say("Added"),two=say("PC folder")+",Xbox .iso",changes=say("Change")+","+say("Remove"),redo=say("Add again")+","+changes;
                string aboutC2c="OutRun 2006: Coast 2 Coast | "+say("15 OutRun 2 courses, reverse courses and 21 songs"),aboutOr2="OutRun 2 | "+say("4 Scud Race and 3 Daytona courses, 2 songs");
                Check(boxes.Length==2&&shown(boxes[0])==aboutC2c&&shown(boxes[1])==aboutOr2&&buttons(boxes[0])==two&&buttons(boxes[1])=="Xbox .iso","Fresh window: "+shown(boxes[0])+" / "+shown(boxes[1])+" / "+buttons(boxes[0]));picture("1-nothing-added");
                Check(form.ActiveControl==boxes[0].First,"The first button isn't chosen");
                foreach(var box in boxes){var inOrder=box.Controls.OfType<ArcadeButton>().OrderBy(b=>b.TabIndex).Select(b=>b.Text).ToArray();Check(String.Join(",",inOrder).EndsWith(redo)&&inOrder[0]==box.First.Text,"Tab order: "+String.Join(",",inOrder));}
                Check(String.Join(",",boxes[0].Kinds().Items.Cast<ToolStripItem>().Select(t=>t.Text))==two,"The two kinds of copy");
                foreach(var c in form.Controls.OfType<Label>().Concat(boxes.SelectMany(b=>b.Controls.OfType<Label>())).Where(l=>l.Text.Length>0&&!(l is LookLabel))) {
                    string face=GdiFace(c.Font);Check(face==c.Font.Name&&face.StartsWith("OutRun Launcher "+(night?"Night":"Day")),"Not in the launcher font ("+code+"): "+c.Text+" in "+face+", not "+c.Font.Name);
                }
                string before=Snapshot(game.Resources);
                // Copies that can't be used: said in the card, and nothing starts.
                Action<string,string,string> refused=(first,second,name)=>{
                    Check(!form.Busy&&shown(boxes[0]).Contains(first)&&shown(boxes[1]).Contains(second)&&buttons(boxes[0])==two&&buttons(boxes[1])=="Xbox .iso",name+": "+shown(boxes[0])+shown(boxes[1]));picture(name);Unchanged(game,before,name);
                };
                boxes[0].Choose(root);boxes[1].Choose(Path.Combine(c2c,"Scripts"));refused(say("This isn't an OutRun 2006: Coast 2 Coast PC folder. Choose the folder that has Stage and Scripts in it."),say("This file can't be found."),"2-wrong-file-and-folder");
                string ps2=Path.Combine(root,"PlayStation 2 game.iso");File.WriteAllBytes(ps2,OtherDisc("PLAYSTATION",On("SYSTEM.CNF;1",new byte[9])));foreach(var b in boxes)b.Choose(ps2);
                refused(say(XboxImage.PlayStationC2c),say(XboxImage.PlayStationOutRun2),"2-playstation");File.Delete(ps2);
                boxes[0].Choose(iso);boxes[1].Choose(c2cDisc);refused(say(XboxImage.OutRun2Instead),say(XboxImage.C2cInstead),"2-discs-swapped");
                string part=Directory.GetFiles(Path.Combine(c2c,"Stage","ALPI"),"*.sz")[0],away=part+".away",less=Path.Combine(root,"less.iso");
                File.WriteAllBytes(less,MadeUpImage(MadeUpFiles("a").Where(f=>f.Key!="CS_ENV_7C_SIN.GZ").ToDictionary(f=>f.Key,f=>f.Value)));
                File.Move(part,away);try{boxes[0].Choose(c2c);}finally{File.Move(away,part);}boxes[1].Choose(less);File.Delete(less);
                refused(start("This isn't a complete PC copy of Coast 2 Coast. Missing: {0}."),start("This OutRun 2 disc image doesn't have all Scud Race and Daytona files. Missing: {0}."),"3-missing-files");
                // A copy that can be used is added straight away. Cancel changes nothing.
                Action<int,string> cancel=(at,name)=>{
                    Check(form.Busy&&close.Text==say("Cancel")&&form.ActiveControl==close&&buttons(boxes[at])==""&&shown(boxes[at]).Contains(say("Adding courses"))&&!shown(boxes[at]).Contains(added)&&boxes[1-at].Controls.OfType<ArcadeButton>().All(x=>!x.Enabled),"While it works: "+shown(boxes[at]));
                    Check(boxes[at].Controls.OfType<ImportProgress>().Single().Visible&&close.DialogResult==DialogResult.None,"The bar, or Cancel would close the window");picture(name);
                    close.PerformClick();Check(shown(boxes[at]).Contains(say("Cancelling"))&&!close.Enabled,"Cancelling: "+shown(boxes[at]));wait();
                    Check(shown(boxes[at]).Contains(say("Cancelled")+". "+say("Nothing was changed."))&&close.Text==say("Close")&&close.Enabled,"Cancel: "+shown(boxes[at]));
                };
                boxes[1].Choose(iso);cancel(1,"5-working");Unchanged(game,before,"Cancel in the window");Check(buttons(boxes[1])=="Xbox .iso","After Cancel: "+buttons(boxes[1]));picture("6-cancelled");
                choose(boxes[0],c2c);string folder=Path.GetFileName(c2c);
                Check(shown(boxes[0]).Contains(say("15 OutRun 2 courses, reverse courses and 21 songs"))&&shown(boxes[0]).Contains(added)&&shown(boxes[0]).EndsWith(folder)&&buttons(boxes[0])==changes&&buttons(boxes[1])=="Xbox .iso"&&shown(boxes[1])==aboutOr2,"Coast 2 Coast added: "+shown(boxes[0])+" / "+buttons(boxes[0])+" / "+shown(boxes[1]));picture("7-one-added");
                choose(boxes[1],iso);Check(shown(boxes[1]).Contains(added)&&shown(boxes[1]).EndsWith(Path.GetFileName(iso)),"OutRun 2 added: "+shown(boxes[1]));picture("8-both-added");
                Check(game.ExtraCoursesInstalled()==All&&game.XboxCoursesInstalled()==67&&!boxes.Any(b=>shown(b).Contains(All.ToString())),"The window didn't add both, or counts files");
                // Another copy: cancelled, the old one stays; else it takes its place.
                before=Snapshot(game.Resources);boxes[0].Choose(c2cDisc);cancel(0,"8-changing");Unchanged(game,before,"Cancel of a change");Check(shown(boxes[0]).Contains(added)&&shown(boxes[0]).EndsWith(folder)&&buttons(boxes[0])==changes,"After a cancelled change: "+shown(boxes[0]));picture("8-change-cancelled");
                choose(boxes[0],c2cDisc);Check(game.ExtraC2cFolder==c2cDisc&&game.ExtraCoursesInstalled()==All&&game.XboxCoursesInstalled()==67&&shown(boxes[0]).EndsWith(Path.GetFileName(c2cDisc)),"Disc added in the window: "+shown(boxes[0]));picture("8-both-from-discs");
                // The courses in reverse: a copy that doesn't have (all of) them, and an import made before there were any.
                string none=say("This copy doesn't have the courses in reverse."),again=say(PortableGame.AddAgain);
                if(language==1)foreach(var copy in new[]{Tuple.Create("no-reverse",Normal,none),Tuple.Create("some-reverse",Normal+OriginalReverse,@"Stage\PALM_R\obj_course_obj_cs_palm_r_pmt.sz")}) {  // (the work is the same in every language)
                    choose(boxes[0],Path.Combine(root,copy.Item1));
                    Check(game.ExtraCoursesInstalled()==copy.Item2&&shown(boxes[0]).Contains(copy.Item3)&&shown(boxes[0]).Contains(added)&&buttons(boxes[0])==changes,"Added "+copy.Item1+": "+shown(boxes[0]));picture("8-"+copy.Item1+"-added");
                    boxes[0].ShowSaved();Check(shown(boxes[0]).Contains(copy.Item3),"Opened again with "+copy.Item1+": "+shown(boxes[0]));
                }
                if(language==1)choose(boxes[0],c2cDisc);
                AsBefore(game);boxes[0].ShowSaved();Check(shown(boxes[0]).Contains(again)&&buttons(boxes[0])==redo,"An older import: "+shown(boxes[0])+" / "+buttons(boxes[0]));picture("8-older-import");
                button(boxes[0],say("Add again")).PerformClick();wait();Check(game.ExtraCoursesInstalled()==All&&!shown(boxes[0]).Contains(again)&&buttons(boxes[0])==changes&&form.ActiveControl!=close,"Added again without choosing: "+shown(boxes[0]));
                // A converted file is lost; the player's copy is moved.
                string lost=Directory.GetFiles(Path.Combine(game.ExtraPath,"Stage","6A"))[0];File.Move(lost,lost+".away");boxes[1].ShowSaved();
                Check(shown(boxes[1]).Contains(say("Some course files are missing or have changed. Add them again, or remove them."))&&!shown(boxes[1]).Contains(added)&&buttons(boxes[1])==redo,"Lost file: "+shown(boxes[1]));picture("9-converted-file-lost");File.Move(lost+".away",lost);
                File.Move(iso,iso+".away");boxes[1].ShowSaved();Check(shown(boxes[1]).Contains(say("Your copy isn't where it was, so its songs don't play. Use Change to choose it again."))&&buttons(boxes[1])==changes,"Copy moved: "+shown(boxes[1]));picture("9-copy-moved");File.Move(iso+".away",iso);boxes[1].ShowSaved();
                // Remove asks first.
                string asked=null;form.Confirm=text=>{asked=text;return false;};button(boxes[0],say("Remove")).PerformClick();wait();Check(game.ExtraCoursesInstalled()==All&&asked==String.Format(say("Remove the {0} courses and songs from this game? Your own copy isn't touched."),"Coast 2 Coast"),"Removed although the answer was No, or asked: "+asked);
                form.Confirm=text=>true;button(boxes[0],say("Remove")).PerformClick();wait();Check(!game.ExtraCoursesPresent()&&shown(boxes[0])==aboutC2c&&buttons(boxes[0])==two&&buttons(boxes[1])==changes&&game.XboxCoursesInstalled()==67,"Remove: "+shown(boxes[0]));picture("10-one-removed");
                form.Close();
            }
            Check(ExtraTexts.Language==1,"Setup stays in English");
            using(var form=new ExtraCoursesForm(game,true){Opacity=0,ShowInTaskbar=false}) {
                form.Show();Application.DoEvents();var box=form.Controls.OfType<CourseBox>().Last();var name=box.Controls.OfType<Label>().Single(l=>l.Visible&&l.AccessibleDescription==iso);
                Check(name.Text==Path.GetFileName(iso)&&box.Controls.OfType<ArcadeButton>().Count(b=>b.Visible&&b.Enabled)==2,"The saved image isn't shown: "+name.Text);form.Close();
            }
            game.RemoveXboxCourses();Console.WriteLine("PASS: the Extra courses window adds, cancels, changes and removes each ("+code+")");
        }
    }
}
