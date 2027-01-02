using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Web.Script.Serialization;

namespace Outrun.Setup {
    internal sealed class ImportedFile { public string path; public long bytes; }
    internal sealed class ImportManifest {
        public int schema=1,assetPatchVersion=0;
        public string titleId="58410968",revision="0.0.1.5",runtimePatchVersion=PortableGame.Version(),xexSha256=GameValidation.XexSha256;
        public List<ImportedFile> files=new List<ImportedFile>();
    }
    internal sealed class ImportMove {public string source,target,backup;public bool existed;}  // source null: target is taken away
    internal sealed class ImportJournal {public string stage;public bool committed;public List<ImportMove> moves=new List<ImportMove>();}
    // Journal/staging approach adapted from the project-owned BBR launcher.
    // OutRun retains its own package validation, artwork and runtime patches.
    internal sealed class PortableGame {
        // This launcher's own version (AssemblyInfo.cs): 0.9.6, or 0.9.6a. The card shows it, and an import notes it (only for information).
        internal static string Version(){var v=typeof(PortableGame).Assembly.GetName().Version;return v.Major+"."+v.Minor+"."+v.Build+(v.Revision>0?((char)('a'+v.Revision-1)).ToString():"");}
        internal readonly string Root,Resources,Assets;
        readonly JavaScriptSerializer json=new JavaScriptSerializer();
#if OUTRUN_PORTABLE_TESTS
        internal Action<int> AfterMoveForTest;
        internal bool ReadyForTest;  // (ExtraCoursesTests: no game files)
#endif
        [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]static extern bool MoveFileEx(string a,string b,uint flags);
        internal PortableGame(string root) {
            Root=Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar);
            if(Root.Length<4)throw new IOException("Extract into a portable folder below a drive root.");
            Resources=Path.Combine(Root,"resources");Assets=Path.Combine(Resources,"assets");Paths.CheckParents(Resources);
        }
        string ManifestPath {get{return Path.Combine(Resources,"import-manifest.json");}}
        string JournalPath {get{return Path.Combine(Resources,".import-journal.json");}}
        static bool Exists(string p){return File.Exists(p)||Directory.Exists(p);}
        static void Move(string a,string b){Directory.CreateDirectory(Path.GetDirectoryName(b));if(Directory.Exists(a))Directory.Move(a,b);else File.Move(a,b);}
        static void Remove(string p){Paths.CheckParents(p);if(Directory.Exists(p)){Writable(p);Directory.Delete(p,true);}else if(File.Exists(p)){File.SetAttributes(p,FileAttributes.Normal);File.Delete(p);}}
        // (Windows doesn't delete a read-only file. What a link leads to is left alone.)
        static void Writable(string folder) {
            foreach(string p in Directory.GetFiles(folder))if((File.GetAttributes(p)&FileAttributes.ReadOnly)!=0)File.SetAttributes(p,FileAttributes.Normal);
            foreach(string p in Directory.GetDirectories(folder)) {
                var kind=File.GetAttributes(p);if((kind&FileAttributes.ReparsePoint)!=0)continue;
                if((kind&FileAttributes.ReadOnly)!=0)File.SetAttributes(p,kind&~FileAttributes.ReadOnly);Writable(p);
            }
        }
        // A staging folder without a journal is only waste: one that can't be deleted now goes at a later start (Recover).
        static void RemoveStage(string stage){try{Remove(stage);}catch(IOException){}catch(UnauthorizedAccessException){}}
        internal void WriteJson(string path,object value) {
            string temp=path+".tmp-"+Guid.NewGuid().ToString("N");Paths.CheckParents(path);
            try {
                using(var file=new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None)) {
                    byte[] bytes=Encoding.UTF8.GetBytes(json.Serialize(value));file.Write(bytes,0,bytes.Length);file.Flush(true);
                }
                if(!MoveFileEx(temp,path,1|8))throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            }finally{if(File.Exists(temp))File.Delete(temp);}
        }
        internal FileStream Lock(){Directory.CreateDirectory(Resources);Paths.CheckParents(Resources);return new FileStream(Path.Combine(Resources,".import.lock"),FileMode.OpenOrCreate,FileAccess.ReadWrite,FileShare.None,1,FileOptions.DeleteOnClose);}
        internal bool Ready() {
            try {
                if(File.Exists(JournalPath))return false;
#if OUTRUN_PORTABLE_TESTS
                if(ReadyForTest)return true;
#endif
                var m=json.Deserialize<ImportManifest>(File.ReadAllText(ManifestPath));
                if(m==null||m.schema!=1||m.titleId!="58410968"||m.revision!="0.0.1.5"||m.xexSha256!=GameValidation.XexSha256||m.assetPatchVersion!=0||m.files==null||m.files.Count==0)return false;
                if(!m.files.Any(f=>f.path=="default.xex"))return false;
                foreach(var f in m.files){string path=Paths.Child(Assets,f.path);if(!File.Exists(path)||new FileInfo(path).Length!=f.bytes)return false;}
                GameValidation.Check(Assets);return File.Exists(Path.Combine(Resources,"outrun.toml"));
            }catch(IOException){return false;}catch(ArgumentException){return false;}catch(InvalidOperationException){return false;}
        }
        internal static void ValidatePackage(string path) {
            using(var package=new StfsPackage(path,false))using(var sha=SHA256.Create())
                if(BitConverter.ToString(sha.ComputeHash(package.ReadFile("default.xex"))).Replace("-","")!=GameValidation.XexSha256)
                    throw new InvalidDataException("Unsupported OutRun executable revision. This runtime requires version 0.0.1.5.");
        }
        internal static List<string> FindPackages(string folder,bool nested,CancellationToken cancel) {
            var result=new List<string>();var queue=new Queue<Tuple<string,int>>();queue.Enqueue(Tuple.Create(Path.GetFullPath(folder),0));int files=0,folders=0;
            while(queue.Count>0) {
                cancel.ThrowIfCancellationRequested();var current=queue.Dequeue();Paths.CheckParents(current.Item1);
                foreach(string path in Directory.EnumerateFiles(current.Item1)) {
                    cancel.ThrowIfCancellationRequested();if(++files>2048)throw new IOException("Choose a smaller package folder.");
                    try {
                        using(var input=File.OpenRead(path)){byte[] magic=new byte[4];if(input.Read(magic,0,4)!=4)continue;string tag=Encoding.ASCII.GetString(magic);if(tag!="LIVE"&&tag!="PIRS"&&tag!="CON ")continue;}
                        ValidatePackage(path);result.Add(path);
                    }catch(IOException){}catch(UnauthorizedAccessException){}
                }
                if(nested&&current.Item2<4)foreach(string child in Directory.EnumerateDirectories(current.Item1)) {
                    if((File.GetAttributes(child)&FileAttributes.ReparsePoint)!=0||new[]{"resources","Game","userdata","cache","logs"}.Contains(Path.GetFileName(child),StringComparer.OrdinalIgnoreCase))continue;
                    if(++folders>256)throw new IOException("Choose a smaller package folder.");queue.Enqueue(Tuple.Create(child,current.Item2+1));
                }
            }
            return result.OrderBy(p=>p,StringComparer.OrdinalIgnoreCase).ToList();
        }
        string NewStage(){string p=Path.Combine(Resources,".import-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(p);return p;}
        internal static void CopyTree(string source,string dest,CancellationToken cancel) {
            Paths.CheckParents(source);Paths.CheckParents(dest);Directory.CreateDirectory(dest);
            foreach(string p in Directory.EnumerateFiles(source)){cancel.ThrowIfCancellationRequested();Paths.CheckParents(p);File.Copy(p,Path.Combine(dest,Path.GetFileName(p)),false);}
            foreach(string p in Directory.EnumerateDirectories(source)){cancel.ThrowIfCancellationRequested();CopyTree(p,Path.Combine(dest,Path.GetFileName(p)),cancel);}
        }
        void AddManifest(string stage,string data,Dictionary<string,string> replacements) {
            var manifest=new ImportManifest();foreach(string p in Directory.GetFiles(data,"*",SearchOption.AllDirectories))manifest.files.Add(new ImportedFile{path=p.Substring(data.Length+1).Replace('\\','/'),bytes=new FileInfo(p).Length});
            string file=Path.Combine(stage,"manifest.json");WriteJson(file,manifest);replacements.Add("import-manifest.json",file);
        }
        void FreshConfig(string stage,Dictionary<string,string> replacements) {
            if(replacements.ContainsKey("outrun.toml")||File.Exists(Path.Combine(Resources,"outrun.toml")))return;
            string file=Path.Combine(stage,"config.toml");File.Copy(Path.Combine(Resources,"defaults.toml"),file);replacements.Add("outrun.toml",file);
        }
        // Puts the staged `replacements` (target -> staged file or folder) in place and takes `removals` away, all or
        // nothing: the journal undoes a commit that was cut off (Recover).
        void Commit(string stage,Dictionary<string,string> replacements,CancellationToken cancel,IEnumerable<string> removals=null) {
            var journal=new ImportJournal{stage=Path.GetFileName(stage)};int i=0;
            foreach(var pair in replacements)journal.moves.Add(new ImportMove{source=pair.Value.Substring(stage.Length+1),target=pair.Key,backup="backup/"+(i++),existed=Exists(Paths.Child(Resources,pair.Key))});
            if(removals!=null)foreach(string name in removals)if(Exists(Paths.Child(Resources,name)))journal.moves.Add(new ImportMove{target=name,backup="backup/"+(i++),existed=true});
            cancel.ThrowIfCancellationRequested();WriteJson(JournalPath,journal);
            // Cancellation ends here: finish or recover this short durable commit.
            try {i=0;foreach(var op in journal.moves) {
                string target=Paths.Child(Resources,op.target),backup=Paths.Child(stage,op.backup);
                if(op.existed)Move(target,backup);if(op.source!=null)Move(Paths.Child(stage,op.source),target);
#if OUTRUN_PORTABLE_TESTS
                if(AfterMoveForTest!=null)AfterMoveForTest(++i);
#endif
            }journal.committed=true;WriteJson(JournalPath,journal);}catch{RecoverLocked();throw;}
            RecoverLocked();
        }
        bool AllowedTarget(string name){return new[]{"assets","userdata","cache","logs","outrun.toml","pc-settings.toml","multiplayer-settings.toml","wheel.toml","input-bindings.toml","textures","screenshots","import-manifest.json","extra"}.Contains(name)||Regex.IsMatch(name,@"^extra/(Stage/[A-Z0-9]+(_R)?|Scripts/csc_data_[a-z]+\.bin|[a-z0-9]+(-reverse)?-manifest\.txt)\z")||Regex.IsMatch(name,@"^outrun\.toml\.before-lan-[A-Za-z0-9-]+\.bak$");}
        void RecoverLocked() {
            if(!File.Exists(JournalPath))return;var j=json.Deserialize<ImportJournal>(File.ReadAllText(JournalPath));Guid id;
            if(j==null||j.stage==null||j.stage.Length!=40||!j.stage.StartsWith(".import-")||!Guid.TryParseExact(j.stage.Substring(8),"N",out id)||j.moves==null)throw new IOException("Invalid import journal. Keep resources intact and report the error.");
            string stage=Paths.Child(Resources,j.stage);
            foreach(var op in j.moves){if(!AllowedTarget(op.target))throw new IOException("Invalid journal target.");Paths.Child(Resources,op.target);if(op.source!=null)Paths.Child(stage,op.source);Paths.Child(stage,op.backup);}
            if(!j.committed)foreach(var op in j.moves.AsEnumerable().Reverse()) {
                string target=Paths.Child(Resources,op.target),backup=Paths.Child(stage,op.backup);
                if(Exists(backup)){if(Exists(target))Remove(target);Move(backup,target);}else if(!op.existed&&op.source!=null&&!Exists(Paths.Child(stage,op.source))&&Exists(target))Remove(target);
            }
            File.Delete(JournalPath);RemoveStage(stage);
        }
        internal void Recover(){using(Lock()){RecoverLocked();foreach(string p in Directory.GetDirectories(Resources,".import-*")){Guid id;string n=Path.GetFileName(p);if(n.Length==40&&Guid.TryParseExact(n.Substring(8),"N",out id))RemoveStage(p);}}}
        internal void CheckNotRunning() {
            foreach(var p in Process.GetProcessesByName("outrun"))using(p){try{if(String.Equals(Path.GetDirectoryName(p.MainModule.FileName),Resources,StringComparison.OrdinalIgnoreCase))throw new IOException(ExtraTexts.Say("Close this OutRun copy before changing game files."));}catch(System.ComponentModel.Win32Exception){throw new IOException(ExtraTexts.Say("Close OutRun before importing or changing settings."));}}
        }
        internal void Import(string packagePath,Action<int,string> report,CancellationToken cancel) {
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(Ready())throw new IOException("Game files are already imported. Your working installation has been preserved.");
                ValidatePackage(packagePath);cancel.ThrowIfCancellationRequested();string stage=NewStage();
                try {
                    var replacements=new Dictionary<string,string>();string data=Path.Combine(stage,"assets");
                    using(var package=new StfsPackage(packagePath,false))package.Extract(data,(p,s)=>report(p*90/100,"Importing game files"),cancel);
                    GameValidation.Check(data);replacements.Add("assets",data);FreshConfig(stage,replacements);AddManifest(stage,data,replacements);
                    report(95,"Finishing import…");Commit(stage,replacements,cancel);report(100,"Ready to play.");
                }finally{if(!File.Exists(JournalPath))RemoveStage(stage);}
            }
        }
        internal string LegacyResources(string folder) {
            foreach(string p in new[]{Path.Combine(folder,"Game"),Path.Combine(folder,"resources"),folder})if(File.Exists(Path.Combine(p,"assets","default.xex")))return Path.GetFullPath(p);return null;
        }
        internal List<string> NearbyLegacy() {
            var list=new List<string>();foreach(string root in new[]{Root,Path.GetDirectoryName(Root),Path.Combine(Path.GetDirectoryName(Root),"OutRun Online Arcade Setup")}){string p=LegacyResources(root);if(p!=null&&!String.Equals(p,Resources,StringComparison.OrdinalIgnoreCase)&&!list.Contains(p))list.Add(p);}return list;
        }
        internal void Migrate(string source,Action<int,string> report,CancellationToken cancel) {
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(Ready())throw new IOException("This installation is already ready. Migration will not overwrite it.");
                source=LegacyResources(source);if(source==null)throw new IOException("Drop the existing installation folder containing Game/assets.");Paths.CheckParents(source);
                if(String.Equals(source,Resources,StringComparison.OrdinalIgnoreCase))throw new IOException("Choose the old installation, not this resources folder.");
                GameValidation.Check(Path.Combine(source,"assets"));string stage=NewStage();
                try {
                    var replacements=new Dictionary<string,string>();string data=Path.Combine(stage,"assets");report(5,"Copying existing game files…");
                    CopyTree(Path.Combine(source,"assets"),data,cancel);GameValidation.Check(data);replacements.Add("assets",data);
                    // (player files: Button Mapping, texture packs and the AI cache, screenshots too, and the
                    // courses imported from the player's own copies of other games: extra)
                    var names=new List<string>{"userdata","cache","logs","outrun.toml","pc-settings.toml","multiplayer-settings.toml","wheel.toml","input-bindings.toml","textures","screenshots","extra"};
                    names.AddRange(Directory.GetFiles(source,"outrun.toml.before-lan-*.bak").Select(Path.GetFileName));
                    foreach(string name in names) {
                        string old=Path.Combine(source,name),dest=Path.Combine(Resources,name),copy=Path.Combine(stage,name);
                        if(!Exists(old))continue;if(Exists(dest))throw new IOException("Both locations contain "+name+". Choose a fresh portable folder to preserve both.");
                        if(Directory.Exists(old))CopyTree(old,copy,cancel);else File.Copy(old,copy,false);replacements.Add(name,copy);
                    }
                    FreshConfig(stage,replacements);AddManifest(stage,data,replacements);report(95,"Finishing migration…");Commit(stage,replacements,cancel);report(100,"Ready to play. Old installation preserved.");
                }finally{if(!File.Exists(JournalPath))RemoveStage(stage);}
            }
        }
        internal void ApplyExtras(bool fullscreen,bool shortcut,string desktop=null) {
            if(!fullscreen&&!shortcut)return;using(Lock()) {
                CheckNotRunning();RecoverLocked();if(!Ready())throw new IOException("Import the game before applying Extras.");
                string link=Path.Combine(desktop??Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),"OutRun Online Arcade.lnk");
                if(shortcut&&Exists(link))throw new IOException("An OutRun shortcut already exists. It was preserved. Uncheck Create desktop shortcut to play.");
                if(fullscreen)WriteFullscreen(true);
                if(shortcut)CreateShortcut(link);
            }
        }
        // Start in fullscreen as the game will start: pc-settings.toml (Display > Display Mode, which wins)
        // or else outrun.toml. The Setup screen shows it, so a game set to fullscreen in its menus is not
        // shown as windowed here (and unticking the box makes it windowed again).
        static readonly Regex FullscreenLine=new Regex(@"(?m)^[ \t]*fullscreen[ \t]*=[^\r\n]*");
        internal bool Fullscreen {get{
            foreach(string name in new[]{"pc-settings.toml","outrun.toml"}) {
                try {
                    string path=Path.Combine(Resources,name);if(!File.Exists(path))continue;
                    var m=FullscreenLine.Match(File.ReadAllText(path));
                    if(m.Success)return m.Value.Split('=')[1].Split('#')[0].Trim()=="true";
                }catch(IOException){}catch(UnauthorizedAccessException){}
            }
            return false;
        }}
        internal void SetFullscreen(bool on) {
            if(on==Fullscreen)return;
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(!Ready())throw new IOException("Import the game before changing the display mode.");
                WriteFullscreen(on);
            }
        }
        // Both files at once (the native settings override the runtime TOML). Call under Lock().
        void WriteFullscreen(bool on) {
            string line=on?"fullscreen = true":"fullscreen = false";
            string config=Path.Combine(Resources,"outrun.toml"),text=File.ReadAllText(config);
            if(FullscreenLine.Matches(text).Count>1)throw new IOException("Duplicate fullscreen setting.");
            text=FullscreenLine.IsMatch(text)?FullscreenLine.Replace(text,line):line+"\n"+text;
            string stage=NewStage();try {
                var replacements=new Dictionary<string,string>();string next=Path.Combine(stage,"config.toml");File.WriteAllText(next,text,new UTF8Encoding(false));replacements.Add("outrun.toml",next);
                string pc=Path.Combine(Resources,"pc-settings.toml");if(File.Exists(pc)) {
                    string settings=File.ReadAllText(pc);if(FullscreenLine.Matches(settings).Count!=1)throw new IOException("Invalid native fullscreen setting.");
                    string f=Path.Combine(stage,"pc.toml");File.WriteAllText(f,FullscreenLine.Replace(settings,line),new UTF8Encoding(false));replacements.Add("pc-settings.toml",f);
                }
                Commit(stage,replacements,CancellationToken.None);
            }finally{if(!File.Exists(JournalPath))RemoveStage(stage);}
        }
        // A new resources\pc-settings.toml: the game's own first line and defaults (src/pc_settings_store.cpp).
        // (Without that first line a Direct3D 12 pick reads as an old file's default and is ignored.)
        internal const string NewDisplaySettings="# OutRun PC display settings (gpu only once picked in Settings).\nfullscreen = false\nresolution_scale = 1\nshow_fps = false\n"+
            "outrun_window_resolution = 0\noutrun_present_filter = 0\noutrun_aspect = 0\ngpu_native_texture_filtering = 0\n"+
            "gpu_native_msaa = 4\ncolor_saturation = 1.0\ncolor_contrast = 1.0\ncolor_black_level = 0.0\noutrun_hud = 0\noutrun_frame_rate = 60\n"+
            "outrun_hud_position = 0\noutrun_reflections = 0\n";
        // A new pc-settings.toml keeps the display mode outrun.toml has (its own fullscreen line wins from then on).
        string NewSettings(){return Fullscreen?FullscreenLine.Replace(NewDisplaySettings,"fullscreen = true"):NewDisplaySettings;}
        // Game language: the Xbox 360 language id the game reads at boot (the SDK's user_language,
        // saved in pc-settings.toml). The game's files hold these five; English is the default, as on a
        // console set to English. No line means English, so English removes the line.
        internal static readonly int[] LanguageIds={1,3,4,5,6};
        static readonly Regex LanguageLine=new Regex(@"(?m)^[ \t]*user_language[ \t]*=[^\r\n]*(\r?\n|$)");
        internal int Language {get{
            try {
                string pc=Path.Combine(Resources,"pc-settings.toml");
                if(File.Exists(pc)) {
                    var m=LanguageLine.Match(File.ReadAllText(pc));
                    int id;if(m.Success&&Int32.TryParse(m.Value.Split('=')[1].Split('#')[0].Trim(),out id)&&LanguageIds.Contains(id))return id;
                }
            }catch(IOException){}catch(UnauthorizedAccessException){}
            return 1;
        }}
        internal void SetLanguage(int id) {
            if(!LanguageIds.Contains(id))throw new ArgumentOutOfRangeException("id","Unknown game language.");
            if(id==Language)return;
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(!Ready())throw new IOException("Import the game before choosing its language.");
                string pc=Path.Combine(Resources,"pc-settings.toml");
                string text=File.Exists(pc)?File.ReadAllText(pc):NewSettings();
                if(LanguageLine.Matches(text).Count>1)throw new IOException("Duplicate language setting in pc-settings.toml.");
                text=LanguageLine.Replace(text,"");
                if(id!=1)text=(text.Length==0||text.EndsWith("\n")?text:text+"\n")+"user_language = "+id+"\n";
                string stage=NewStage();try {
                    string f=Path.Combine(stage,"pc.toml");File.WriteAllText(f,text,new UTF8Encoding(false));
                    Commit(stage,new Dictionary<string,string>{{"pc-settings.toml",f}},CancellationToken.None);
                }finally{if(!File.Exists(JournalPath))RemoveStage(stage);}
            }
        }
        // Steering wheel (src/wheel_input.h): "outrun_wheel = true" in pc-settings.toml turns it on; off
        // (the default, as the Xbox 360 original had no wheel support) removes the line.
        static readonly Regex WheelLine=new Regex(@"(?m)^[ \t]*outrun_wheel[ \t]*=[^\r\n]*(\r?\n|$)");
        internal bool Wheel {get{
            try {
                string pc=Path.Combine(Resources,"pc-settings.toml");
                if(File.Exists(pc)) {
                    var m=WheelLine.Match(File.ReadAllText(pc));
                    if(m.Success)return m.Value.Split('=')[1].Split('#')[0].Trim()=="true";
                }
            }catch(IOException){}catch(UnauthorizedAccessException){}
            return false;
        }}
        internal void SetWheel(bool on) {
            if(on==Wheel)return;
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(!Ready())throw new IOException("Import the game before turning on the steering wheel.");
                string pc=Path.Combine(Resources,"pc-settings.toml");
                string text=File.Exists(pc)?File.ReadAllText(pc):NewSettings();
                if(WheelLine.Matches(text).Count>1)throw new IOException("Duplicate steering wheel setting in pc-settings.toml.");
                text=WheelLine.Replace(text,"");
                if(on)text=(text.Length==0||text.EndsWith("\n")?text:text+"\n")+"outrun_wheel = true\n";
                string stage=NewStage();try {
                    string f=Path.Combine(stage,"pc.toml");File.WriteAllText(f,text,new UTF8Encoding(false));
                    Commit(stage,new Dictionary<string,string>{{"pc-settings.toml",f}},CancellationToken.None);
                }finally{if(!File.Exists(JournalPath))RemoveStage(stage);}
            }
        }
        // Extra courses (GitHub issues #10 and #8, docs/EXTRA-COURSES.md), converted from the player's own copies of
        // other games into resources\extra, each set with its own manifest (Or2Converter.cs, ExtraSet; the game checks
        // it in src/extra_courses.cpp and extra_routes.cpp):
        //   the 15 OutRun 2 stages, from OutRun 2006: Coast 2 Coast: the folder of the PC edition, or a disc image of the
        //   original Xbox edition. One at a time: adding from the other one replaces them. With them, in two sets of their own,
        //   the same stages and the game's own 15 in reverse; a copy that doesn't have those still has the others;
        //   Scud Race and Daytona, from a disc image of OutRun 2 for the original Xbox.
        // The player's copies are remembered as extra_c2c_folder (folder or image) and extra_or2_image in pc-settings.toml (TOML strings;
        // src/pc_settings_store.cpp). resources\extra is player data: kept by updates (Updater.cs) and copied by migration.
        internal string ExtraPath {get{return Path.Combine(Resources,"extra");}}
        const string C2cFolder="extra_c2c_folder",Or2Image="extra_or2_image";
        internal static readonly ExtraSet[] C2cSets={ExtraSet.OutRun2,ExtraSet.OutRun2Reverse,ExtraSet.OriginalReverse},XboxSets={ExtraSet.ScudRace,ExtraSet.Daytona};
        // Files listed by intact manifests; -1 when one is missing or doesn't match the files.
        int SetsInstalled(ExtraSet[] sets){int files=0;foreach(var set in sets){int n=set.CheckInstalled(ExtraPath);if(n<0)return -1;files+=n;}return files;}
        // (The courses in reverse only count when they are there: an import before them goes on as it was.)
        internal int ExtraCoursesInstalled(){int files=ExtraSet.OutRun2.CheckInstalled(ExtraPath);return files<0?-1:files+C2cSets.Skip(1).Sum(s=>Math.Max(0,s.CheckInstalled(ExtraPath)));}
        internal const string AddAgain="Add your copy again to get the courses in reverse.";
        // What to say while the OutRun 2 courses are there without all in reverse; null when nothing is missing.
        internal string ReverseMissing() {
            if(C2cSets.All(s=>s.CheckInstalled(ExtraPath)>=0))return null;
            string copy=ExtraC2cFolder,problem=null;
            if(copy!=null&&(File.Exists(copy)||Directory.Exists(copy))&&Or2Courses.CheckSource(copy)==null)Or2Courses.ReverseIn(copy,out problem);
            return problem??ExtraTexts.Say(AddAgain);
        }
        internal int XboxCoursesInstalled(){return SetsInstalled(XboxSets);}
        // Whether anything of the sets is there, complete or not (so Remove can take it away).
        bool SetsPresent(ExtraSet[] sets){return sets.SelectMany(s=>s.Parts).Any(p=>Exists(Path.Combine(ExtraPath,p.Replace('/','\\'))));}
        internal bool ExtraCoursesPresent(){return SetsPresent(C2cSets);}
        internal bool XboxCoursesPresent(){return SetsPresent(XboxSets);}
        internal string ExtraC2cFolder {get{return SavedPlace(C2cFolder);}}
        internal string ExtraOr2Image {get{return SavedPlace(Or2Image);}}
        static Regex PlaceLine(string key){return new Regex(@"(?m)^[ \t]*"+key+@"[ \t]*=[^\r\n]*(\r?\n|$)");}
        string SavedPlace(string key) {
            try {
                string pc=Path.Combine(Resources,"pc-settings.toml");
                if(File.Exists(pc)) {
                    var m=PlaceLine(key).Match(File.ReadAllText(pc));
                    if(m.Success) {
                        string v=m.Value.Substring(m.Value.IndexOf('=')+1).Trim();
                        if(v.Length>2&&v[0]=='"'&&v[v.Length-1]=='"')return v.Substring(1,v.Length-2).Replace("\\\\","\\");
                    }
                }
            }catch(IOException){}catch(UnauthorizedAccessException){}
            return null;
        }
        // The game takes paths of up to 1024 bytes (src/pc_settings_store.cpp, PathValue).
        internal static void CheckExtraFolderValue(string path) {
            if(Encoding.UTF8.GetByteCount(path)>1024)throw new IOException(ExtraTexts.Say("This folder's path is too long. Move Coast 2 Coast to a shorter path."));
        }
        internal static void CheckExtraImageValue(string path) {
            if(Encoding.UTF8.GetByteCount(path)>1024)throw new IOException(ExtraTexts.Say("This file's path is too long. Move the disc image to a shorter path."));
        }
        internal static void CheckExtraPlace(string path){if(File.Exists(path))CheckExtraImageValue(path);else CheckExtraFolderValue(path);}
        // pc-settings.toml as it will be with `place` as its `key` (null: without that line), in `stage`.
        string StagePlace(string stage,string key,string place) {
            string pc=Path.Combine(Resources,"pc-settings.toml");
            string text=File.Exists(pc)?File.ReadAllText(pc):NewSettings();
            text=PlaceLine(key).Replace(text,"");
            if(place!=null)text=(text.Length==0||text.EndsWith("\n")?text:text+"\n")+key+" = \""+place.Replace("\\","\\\\")+"\"\n";
            string f=Path.Combine(stage,"pc.toml");File.WriteAllText(f,text,new UTF8Encoding(false));return f;
        }
        // Converts the player's C2C stages and swaps them in with extra_c2c_folder. Sets this copy doesn't have whole are taken away: what
        // is there always comes from one copy.
        internal Or2ConvertResult ImportExtraCourses(string source,Action<int,string> report,CancellationToken cancel) {
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(!Ready())throw new IOException(ExtraTexts.Say("Import the game before adding extra courses."));
                source=Path.GetFullPath(source);if(source.Length>Path.GetPathRoot(source).Length)source=source.TrimEnd(Path.DirectorySeparatorChar);
                if(Inside(source,Resources))throw new IOException(ExtraTexts.Say("Choose your own copy of Coast 2 Coast, not this game's own folder."));
                string problem=Or2Courses.CheckSource(source);if(problem!=null)throw new InvalidDataException(problem);
                CheckExtraPlace(source);
                return AddSets(C2cSets,(output,progress)=>Or2Courses.Convert(source,output,progress,cancel),C2cFolder,source,ExtraTexts.Say("Added"),report,cancel);
            }
        }
        // The same for the Scud Race and Daytona stages of an OutRun 2 disc image, with extra_or2_image.
        internal Or2ConvertResult ImportXboxCourses(string image,Action<int,string> report,CancellationToken cancel) {
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(!Ready())throw new IOException(ExtraTexts.Say("Import the game before adding extra courses."));
                image=Path.GetFullPath(image);string problem=Or2XboxCourses.CheckSource(image);if(problem!=null)throw new InvalidDataException(problem);
                CheckExtraImageValue(image);
                return AddSets(XboxSets,(output,progress)=>Or2XboxCourses.ConvertImage(image,output,progress,cancel),Or2Image,image,ExtraTexts.Say("Added"),report,cancel);
            }
        }
        // Converts into a staging folder and swaps the sets in, in one journaled step: a file that can't be converted, a
        // cancel or a failed swap leaves everything as it was. Other sets stay. Call under Lock().
        Or2ConvertResult AddSets(ExtraSet[] sets,Func<string,Action<int,string>,Or2ConvertResult> convert,string key,string place,string done,Action<int,string> report,CancellationToken cancel) {
            string stage=NewStage();
            try {
                string extra=Path.Combine(stage,"extra");
                var result=convert(extra,(p,s)=>{if(p<100)report(p*90/100,ExtraTexts.Say("Converting {0}",s));});
                if(result.Errors.Count>0)throw new IOException(ExtraTexts.Say(result.Errors.Count==1?"{0} file could not be converted, so nothing was changed. First: {1}":"{0} files could not be converted, so nothing was changed. First: {1}",result.Errors.Count,result.Errors[0]));
                cancel.ThrowIfCancellationRequested();report(92,ExtraTexts.Say("Writing the course list"));
                var found=sets.Except(result.Without).ToArray();
                foreach(var set in found)set.WriteManifest(extra,result.Written);
                var replacements=new Dictionary<string,string>();
                foreach(var set in found)foreach(string part in set.Parts)replacements.Add("extra/"+part,Path.Combine(extra,part.Replace('/','\\')));
                replacements.Add("pc-settings.toml",StagePlace(stage,key,place));
                report(95,ExtraTexts.Say("Finishing"));
                Commit(stage,replacements,cancel,result.Without.SelectMany(s=>s.Parts.Reverse()).Select(p=>"extra/"+p));
                report(100,done);
                return result;
            }finally{if(!File.Exists(JournalPath))RemoveStage(stage);DropEmptyExtra();}
        }
        // Takes sets and the line with the player's copy away again, in one journaled step. The player's copy is never
        // touched; other sets stay.
        internal void RemoveExtraCourses(){RemoveSets(C2cSets,C2cFolder);}
        internal void RemoveXboxCourses(){RemoveSets(XboxSets,Or2Image);}
        void RemoveSets(ExtraSet[] sets,string key) {
            using(Lock()) {
                CheckNotRunning();RecoverLocked();
                string stage=NewStage();
                try {
                    var replacements=new Dictionary<string,string>();string pc=Path.Combine(Resources,"pc-settings.toml");
                    if(File.Exists(pc)&&PlaceLine(key).IsMatch(File.ReadAllText(pc)))replacements.Add("pc-settings.toml",StagePlace(stage,key,null));
                    // (A set's manifest goes first: without it the game doesn't offer the courses.)
                    Commit(stage,replacements,CancellationToken.None,sets.SelectMany(s=>s.Parts.Reverse()).Select(p=>"extra/"+p));
                }finally{if(!File.Exists(JournalPath))RemoveStage(stage);DropEmptyExtra();}
            }
        }
        // After a removal, or an import that was undone. (An empty folder left behind does no harm.)
        void DropEmptyExtra() {
            try {
                foreach(string folder in new[]{Path.Combine(ExtraPath,"Stage"),Path.Combine(ExtraPath,"Scripts"),ExtraPath})
                    if(Directory.Exists(folder)&&!Directory.EnumerateFileSystemEntries(folder).Any())Directory.Delete(folder);
            }catch(IOException){}catch(UnauthorizedAccessException){}
        }
        // Save & user data folder. Default: resources\userdata. A different folder is
        // stored as one UTF-8 line in resources\userdata-location.txt, which the
        // runtime reads at start-up (src/userdata_location.h). Saves are copied,
        // never moved: the previous folder is always left as it was.
        internal string DefaultUserData {get{return Path.Combine(Resources,"userdata");}}
        string UserDataLocationPath {get{return Path.Combine(Resources,"userdata-location.txt");}}
        internal string UserData {get{
            try {
                if(File.Exists(UserDataLocationPath)) {
                    string chosen=File.ReadAllText(UserDataLocationPath,Encoding.UTF8).Trim().TrimStart('﻿');
                    if(chosen.Length>0&&Path.IsPathRooted(chosen))return Path.GetFullPath(chosen).TrimEnd(Path.DirectorySeparatorChar);
                }
            }catch(IOException){}catch(ArgumentException){}catch(NotSupportedException){}
            return DefaultUserData;
        }}
        internal bool IsDefaultUserData(string path){return SamePath(path,DefaultUserData);}
        static bool SamePath(string a,string b){return String.Equals(Path.GetFullPath(a).TrimEnd(Path.DirectorySeparatorChar),Path.GetFullPath(b).TrimEnd(Path.DirectorySeparatorChar),StringComparison.OrdinalIgnoreCase);}
        internal static bool Inside(string path,string folder){string p=Path.GetFullPath(path).TrimEnd(Path.DirectorySeparatorChar)+Path.DirectorySeparatorChar,f=Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar)+Path.DirectorySeparatorChar;return p.StartsWith(f,StringComparison.OrdinalIgnoreCase);}
        static bool HasFiles(string folder){return Directory.Exists(folder)&&Directory.EnumerateFiles(folder,"*",SearchOption.AllDirectories).Any();}
        internal static string CheckUserDataFolder(string path,string resources,string defaultUserData) {
            if(String.IsNullOrWhiteSpace(path)||!Path.IsPathRooted(path))throw new IOException("Choose a full folder path for saves and user data.");
            path=Path.GetFullPath(path).TrimEnd(Path.DirectorySeparatorChar);
            if(Path.GetPathRoot(path).TrimEnd(Path.DirectorySeparatorChar).Equals(path,StringComparison.OrdinalIgnoreCase))throw new IOException("Choose a folder, not the top of a drive.");
            if(!SamePath(path,defaultUserData)&&(Inside(path,resources)||Inside(resources,path)))throw new IOException("Choose a folder outside this game's resources folder, or use Default.");
            return path;
        }
        // Returns a short note on what happened, for the status line.
        internal string SetUserData(string target) {
            using(Lock()) {
                CheckNotRunning();RecoverLocked();
                target=CheckUserDataFolder(target,Resources,DefaultUserData);string current=UserData;
                if(SamePath(target,current))return null;
                Directory.CreateDirectory(target);string note;
                if(HasFiles(target))note="Using the saves already in "+target+".";
                else if(HasFiles(current)){CopyTree(current,target,CancellationToken.None);note="Saves copied to "+target+". The old folder was kept.";}
                else note="Saves will be stored in "+target+".";
                if(IsDefaultUserData(target)){if(File.Exists(UserDataLocationPath))File.Delete(UserDataLocationPath);}
                else {
                    string temp=UserDataLocationPath+".tmp-"+Guid.NewGuid().ToString("N");
                    try{File.WriteAllText(temp,target+"\r\n",new UTF8Encoding(false));if(!MoveFileEx(temp,UserDataLocationPath,1|8))throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());}
                    finally{if(File.Exists(temp))File.Delete(temp);}
                }
                return note;
            }
        }
        void CreateShortcut(string link) {
            Paths.CheckParents(link);Directory.CreateDirectory(Path.GetDirectoryName(link));string temporary=Path.Combine(Path.GetDirectoryName(link),".outrun-"+Guid.NewGuid().ToString("N")+".lnk");object shell=null,shortcut=null;
            try {
                Type type=Type.GetTypeFromProgID("WScript.Shell");shell=Activator.CreateInstance(type);shortcut=type.InvokeMember("CreateShortcut",System.Reflection.BindingFlags.InvokeMethod,null,shell,new object[]{temporary});
                string exe=Path.Combine(Root,"OutRun Online Arcade.exe");foreach(var item in new Dictionary<string,string>{{"TargetPath",exe},{"WorkingDirectory",Root},{"IconLocation",exe+",0"},{"Description","OutRun Online Arcade"}})shortcut.GetType().InvokeMember(item.Key,System.Reflection.BindingFlags.SetProperty,null,shortcut,new object[]{item.Value});
                shortcut.GetType().InvokeMember("Save",System.Reflection.BindingFlags.InvokeMethod,null,shortcut,null);File.Move(temporary,link);
            }finally{if(shortcut!=null)Marshal.FinalReleaseComObject(shortcut);if(shell!=null)Marshal.FinalReleaseComObject(shell);if(File.Exists(temporary))File.Delete(temporary);}
        }
        internal ProcessStartInfo LaunchInfo() {
            if(!Ready())throw new IOException("Browse for your original game package first.");
            string runtime=Path.Combine(Resources,"outrun.exe");if(!File.Exists(runtime))throw new IOException("Extract the complete portable ZIP including resources.");
            string cpu=CpuCheck.Problem();if(cpu!=null)throw new CpuTooOldException(cpu);
            return new ProcessStartInfo(runtime){WorkingDirectory=Resources,UseShellExecute=false};
        }
        internal Process Launch(){using(Lock()){RecoverLocked();return Process.Start(LaunchInfo());}}
        // The running game from this copy's resources folder, if any (the copy
        // Restart Now starts replaces the one that was started).
        internal Process RunningGame() {
            foreach(var p in Process.GetProcessesByName("outrun")) {
                try{if(String.Equals(Path.GetDirectoryName(p.MainModule.FileName),Resources,StringComparison.OrdinalIgnoreCase))return p;}catch(System.ComponentModel.Win32Exception){}catch(InvalidOperationException){}
                p.Dispose();
            }
            return null;
        }
        // An extracted copy of the package (a folder with default.xex at its top).
        // Only --prepare uses this; the setup window keeps its own package import.
        internal void ImportFolder(string folder,Action<int,string> report,CancellationToken cancel) {
            using(Lock()) {
                CheckNotRunning();RecoverLocked();if(Ready())throw new IOException("Game files are already imported. Your working installation has been preserved.");
                folder=Path.GetFullPath(folder);Paths.CheckParents(folder);
                if(Inside(folder,Root)||Inside(Root,folder))throw new IOException("Choose the extracted game folder, not this game's own folder.");
                GameValidation.Check(folder);cancel.ThrowIfCancellationRequested();string stage=NewStage();
                try {
                    var replacements=new Dictionary<string,string>();string data=Path.Combine(stage,"assets");
                    report(5,"Copying game files");CopyTree(folder,data,cancel);
                    GameValidation.Check(data);replacements.Add("assets",data);FreshConfig(stage,replacements);AddManifest(stage,data,replacements);
                    report(95,"Finishing import…");Commit(stage,replacements,cancel);report(100,"Ready to play.");
                }finally{if(!File.Exists(JournalPath))RemoveStage(stage);}
            }
        }
    }

    internal sealed class CpuTooOldException:Exception{internal CpuTooOldException(string m):base(m){}}

    // The game is built for the x86-64-v2 baseline: SSE4.2 and POPCNT (Intel Core
    // i3/i5/i7 from 2008 (Nehalem) on, AMD FX/APUs from 2011 on). On an older
    // processor outrun.exe would stop with an illegal-instruction crash, so the
    // launcher says so first. GitHub issue #4.
    internal static class CpuCheck {
        const uint PF_SSE4_2_INSTRUCTIONS_AVAILABLE=38;
        [DllImport("kernel32.dll")] static extern bool IsProcessorFeaturePresent(uint feature);
        [DllImport("kernel32.dll",SetLastError=true)] static extern IntPtr VirtualAlloc(IntPtr address,UIntPtr size,uint type,uint protect);
        [DllImport("kernel32.dll",SetLastError=true)] static extern bool VirtualProtect(IntPtr address,UIntPtr size,uint protect,out uint old);
        [DllImport("kernel32.dll",SetLastError=true)] static extern bool VirtualFree(IntPtr address,UIntPtr size,uint type);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void CpuidFn(int leaf,IntPtr regs);

        // cpuid(leaf, int regs[4]) for x64: push rbx; mov r8,rdx; mov eax,ecx; xor ecx,ecx; cpuid;
        // mov [r8],eax; mov [r8+4],ebx; mov [r8+8],ecx; mov [r8+12],edx; pop rbx; ret
        static readonly byte[] Stub={0x53,0x49,0x89,0xD0,0x89,0xC8,0x31,0xC9,0x0F,0xA2,0x41,0x89,0x00,0x41,0x89,0x58,0x04,0x41,0x89,0x48,0x08,0x41,0x89,0x50,0x0C,0x5B,0xC3};

        // EAX, EBX, ECX, EDX of CPUID leaf (subleaf 0), or null when it cannot be read.
        internal static int[] Cpuid(int leaf) {
            if(IntPtr.Size!=8)return null;
            IntPtr code=IntPtr.Zero,regs=IntPtr.Zero;
            try {
                code=VirtualAlloc(IntPtr.Zero,(UIntPtr)4096,0x3000/*MEM_COMMIT|MEM_RESERVE*/,0x04/*PAGE_READWRITE*/);
                if(code==IntPtr.Zero)return null;
                Marshal.Copy(Stub,0,code,Stub.Length);
                uint old;if(!VirtualProtect(code,(UIntPtr)4096,0x20/*PAGE_EXECUTE_READ*/,out old))return null;
                regs=Marshal.AllocHGlobal(16);
                ((CpuidFn)Marshal.GetDelegateForFunctionPointer(code,typeof(CpuidFn)))(leaf,regs);
                var r=new int[4];Marshal.Copy(regs,r,0,4);return r;
            }catch(Exception){return null;}
            finally{if(regs!=IntPtr.Zero)Marshal.FreeHGlobal(regs);if(code!=IntPtr.Zero)VirtualFree(code,UIntPtr.Zero,0x8000/*MEM_RELEASE*/);}
        }

        [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)] struct OsVersionInfo{public int size,major,minor,build,platform;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=128)]public string csd;}
        [DllImport("ntdll.dll")] static extern int RtlGetVersion(ref OsVersionInfo info);
        static int WindowsMajor(){var v=new OsVersionInfo{size=Marshal.SizeOf(typeof(OsVersionInfo))};return RtlGetVersion(ref v)==0?v.major:0;}

        internal static string Name() {
            var max=Cpuid(unchecked((int)0x80000000));
            if(max==null||(uint)max[0]<0x80000004u)return null;
            var b=new List<byte>();
            for(int leaf=0;leaf<3;leaf++)foreach(int v in Cpuid(unchecked((int)0x80000002)+leaf))b.AddRange(BitConverter.GetBytes(v));
            return Encoding.ASCII.GetString(b.ToArray()).TrimEnd('\0').Trim();
        }

        // null when the processor can run the game (or cannot be checked), else the message to show.
        internal static string Problem() {
            if(Environment.GetEnvironmentVariable("OUTRUN_SKIP_CPU_CHECK")=="1")return null;
            bool sse42,popcnt;
            var leaf1=Cpuid(0)!=null&&Cpuid(0)[0]>=1?Cpuid(1):null;
            if(leaf1!=null){sse42=(leaf1[2]&(1<<20))!=0;popcnt=(leaf1[2]&(1<<23))!=0;}
            else{
                // No CPUID: ask Windows. It reports SSE4.2 from Windows 10 on (older versions
                // answer false for flags they don't know, so then let the game try). POPCNT has
                // no flag; every SSE4.2 processor has it.
                try{if(WindowsMajor()<10||IsProcessorFeaturePresent(PF_SSE4_2_INSTRUCTIONS_AVAILABLE))return null;}catch(Exception){return null;}
                sse42=false;popcnt=true;
            }
            if(sse42&&popcnt)return null;
            var missing=new List<string>();if(!sse42)missing.Add("SSE4.2");if(!popcnt)missing.Add("POPCNT");
            return Message(leaf1!=null?Name():null,missing);
        }

        internal static string Message(string name,List<string> missing) {
            return "This processor is too old for OutRun Online Arcade."+Environment.NewLine+Environment.NewLine+
                (name!=null?"Processor: "+name+Environment.NewLine:"")+
                "Missing: "+string.Join(" and ",missing)+" instructions."+Environment.NewLine+Environment.NewLine+
                "The game needs an x86-64 processor with SSE4.2 and POPCNT (x86-64-v2): Intel Core i3/i5/i7 (2008 or later) or AMD FX, Ryzen or newer.";
        }
    }
}
