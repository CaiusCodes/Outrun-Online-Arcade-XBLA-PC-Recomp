using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Threading;
using System.Windows.Forms;

namespace Outrun.Portable {
    internal static class Program {
        [STAThread] static int Main(string[] args) {
            bool windowless=args.Length>0&&(args[0]=="--prepare"||args[0]=="--play"||args[0]=="--convert-or2"||args[0]=="--convert-or2-xbox");
            try {
                AppContext.SetSwitch("Switch.System.IO.UseLegacyPathHandling",false);AppContext.SetSwitch("Switch.System.IO.BlockLongPaths",false);
                if(!windowless){Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);}
                var game=new Outrun.Setup.PortableGame(AppDomain.CurrentDomain.BaseDirectory);
                // --day / --night, last: that look of the launcher, whatever the clock says.
                if(args.Length>0&&(args[args.Length-1]=="--day"||args[args.Length-1]=="--night")){Outrun.Setup.LauncherLook.Forced=args[args.Length-1]=="--night";Array.Resize(ref args,args.Length-1);if(args.Length==0)args=new[]{"--manage"};}
                if(args.Length>=2&&args[0]=="--render-preview") {
                    if(args.Length>2&&args[2]=="extra")using(var form=new Outrun.Setup.ExtraCoursesForm(game,true)){Outrun.Setup.SetupPreview.Render(form,Path.GetFullPath(args[1]),args.Length>3?Int32.Parse(args[3]):0);return 0;}
                    using(var form=new Outrun.Setup.ImportForm(game,null,true)){form.Preview(args.Length>2?args[2]:"ready");Outrun.Setup.SetupPreview.Render(form,Path.GetFullPath(args[1]),args.Length>3?Int32.Parse(args[3]):0);}return 0;
                }
                // An update cut off half-way is undone (or finished) before anything else.
                Outrun.Setup.Updates.RecoverInterrupted(game.Root);
                // --prepare / --play: RecompLauncher (recomplauncher.json). No window.
                // Its lines in UTF-8, as the Linux .sh writes them (the console code page lost letters such as
                // ü and テ in a "can't be found" path).
                if(windowless) {
                    Console.SetOut(new StreamWriter(Console.OpenStandardOutput(),new System.Text.UTF8Encoding(false)){AutoFlush=true});
                    Console.SetError(new StreamWriter(Console.OpenStandardError(),new System.Text.UTF8Encoding(false)){AutoFlush=true});
                }
                // --convert-or2 <Coast 2 Coast folder or Xbox disc image> <new output folder> and --convert-or2-xbox <OutRun 2 disc image>
                // <new output folder>: the extra-courses converters on their own (Or2Converter.cs, Or2XboxCourses.cs;
                // nothing in this game's folder changes), for tools/compare_or2_import.py.
                if(windowless&&args[0].StartsWith("--convert-or2",StringComparison.Ordinal))return Or2Cli.Convert(args,args[0]=="--convert-or2-xbox");
                if(windowless&&args[0]=="--prepare")return LauncherCli.Prepare(game,LauncherCli.GameArgument(args));
                if(windowless&&args[0]=="--play")return LauncherCli.Play(game);
                // --update: the game's Help & Options > Check for Updates > Update.
                // One update window per folder; it starts the game again afterwards.
                if(args.Length==1&&args[0]=="--update") {
                    using(var mutex=new System.Threading.Mutex(false,Outrun.Setup.Updates.MutexName(game.Root))) {
                        bool owned;try{owned=mutex.WaitOne(0);}catch(System.Threading.AbandonedMutexException){owned=true;}
                        if(!owned)return 0;
                        try {
                            game.Recover();
                            Outrun.Setup.Updates.Log(game.Root,"Update window opened (this copy v"+(Outrun.Setup.Updates.InstalledVersion(game.Resources)??"unknown")+")");
                            using(var form=new Outrun.Setup.UpdateForm(game)){Application.Run(form);return form.Succeeded?0:1;}
                        }finally{mutex.ReleaseMutex();}
                    }
                }
                game.Recover();
                bool manage=(args.Length==1&&args[0]=="--manage")||(Control.ModifierKeys&Keys.Shift)!=0;
                string input=null;if(args.Length>0&&!manage){if(args.Length!=1||!(File.Exists(args[0])||Directory.Exists(args[0])))throw new ArgumentException("Open OutRun, drop a package/folder on it, or use --manage.");input=args[0];}
                if(!manage&&input==null&&game.Ready()){game.Launch();return 0;}
                Application.Run(new Outrun.Setup.ImportForm(game,input));return 0;
            }catch(Exception ex){
                if(windowless){Console.Error.WriteLine(ex.Message);return 1;}
                if(args.Length>1&&args[0]=="--render-preview"){File.WriteAllText(args[1]+".error.txt",ex.ToString());return 1;}
                MessageBox.Show(ex.Message,"OutRun Online Arcade",MessageBoxButtons.OK,MessageBoxIcon.Error);return 1;
            }
        }
    }
    internal static class Or2Cli {
        internal static int Convert(string[] args,bool xbox) {
            if(args.Length!=3){Console.Error.WriteLine("Usage: "+args[0]+(xbox?" <OutRun 2 disc image>":" <Coast 2 Coast folder or Xbox disc image>")+" <new output folder>");return 2;}
            string source=Path.GetFullPath(args[1]),output=Path.GetFullPath(args[2]);
            string problem=xbox?Outrun.Setup.Or2XboxCourses.CheckSource(source):Outrun.Setup.Or2Courses.CheckSource(source);
            if(problem!=null){Console.Error.WriteLine(problem);return 1;}
            if(!xbox&&Outrun.Setup.PortableGame.Inside(output,source)){Console.Error.WriteLine("Choose an output folder outside the Coast 2 Coast folder.");return 2;}
            if(File.Exists(output)||Directory.Exists(output)&&Directory.GetFileSystemEntries(output).Length>0){Console.Error.WriteLine("The output folder must be new or empty.");return 2;}
            var watch=Stopwatch.StartNew();
            var result=xbox?Outrun.Setup.Or2XboxCourses.ConvertImage(source,output,null,CancellationToken.None):Outrun.Setup.Or2Courses.Convert(source,output,null,CancellationToken.None);
            foreach(var e in result.Errors)Console.Out.WriteLine("FAIL "+e);
            if(result.Errors.Count==0)foreach(var set in xbox?Outrun.Setup.PortableGame.XboxSets:Outrun.Setup.PortableGame.C2cSets)if(!result.Without.Contains(set))set.WriteManifest(output,result.Written);
            if(result.ReverseProblem!=null)Console.Out.WriteLine(result.ReverseProblem);
            Console.Out.WriteLine("ok "+result.Written.Count+" fail "+result.Errors.Count+" ("+watch.Elapsed.TotalSeconds.ToString("0.0",CultureInfo.InvariantCulture)+" s, "+
                (Process.GetCurrentProcess().PeakWorkingSet64>>20)+" MB memory at most)");
            return result.Errors.Count==0?0:1;
        }
    }
    // RecompLauncher support (recomplauncher.json, docs/RECOMPLAUNCHER.md). Used
    // only when the launcher passes --prepare or --play; without them nothing here runs.
    //   --prepare --game=<package file or folder> (or "--game <path>"): imports the
    //     game files like the setup window, printing "progress <0..1> <text>" lines.
    //     Exit 0 = ready. A wrong pick prints "wrong-input game <reason>" and exits 1,
    //     so the launcher reopens the game row with the reason. Once imported, the copy
    //     is no longer needed (keeps_copy): without --game it only checks and exits 0.
    //   --play: starts the game and waits until it closes (following Restart Now),
    //     returning the game's exit code, so the launcher sees the whole session.
    // Exit codes: 0 ready / normal quit, 1 wrong input or setup failed, 75 game files
    // not imported, 76 resources\outrun.exe missing.
    internal static class LauncherCli {
        internal const int Failed=1,NotImported=75,RuntimeMissing=76;
        internal static string GameArgument(string[] args) {
            for(int i=1;i<args.Length;i++) {
                if(args[i].StartsWith("--game=",StringComparison.Ordinal))return args[i].Substring(7);
                if(args[i]=="--game"&&i+1<args.Length)return args[i+1];
            }
            return null;
        }
        static void Progress(double value,string text) {
            Console.Out.WriteLine("progress "+Math.Max(0,Math.Min(1,value)).ToString("0.###",CultureInfo.InvariantCulture)+" "+text);Console.Out.Flush();
        }
        // The launcher's wrong-file line (its reason is the last thing printed).
        static int WrongInput(string reason) {
            Console.Out.WriteLine("wrong-input game "+reason.Replace("\r"," ").Replace("\n"," "));Console.Out.Flush();return Failed;
        }
        internal static int Prepare(Outrun.Setup.PortableGame game,string input) {
            game.Recover();
            Progress(0,"Checking your copy");
            if(String.IsNullOrEmpty(input)) {
                if(game.Ready()){Progress(1,"Already set up");return 0;}
                return WrongInput("Pick your OutRun Online Arcade package file, the folder that holds it, or its extracted folder with default.xex.");
            }
            if(!(File.Exists(input)||Directory.Exists(input)))return WrongInput("This file or folder can't be found: "+input);
            try {
                if(game.Ready()) {
                    // Only one revision is supported, so the files already imported stay;
                    // a package is still checked so a wrong pick is reported.
                    if(File.Exists(input))Outrun.Setup.PortableGame.ValidatePackage(input);
                    WriteDisplaySettings(game);
                    Progress(1,"Already set up");return 0;
                }
                int last=-1;
                Action<int,string> report=(p,s)=>{if(p==last)return;last=p;Progress(p/100.0,s.TrimEnd('\u2026','.'));};
                if(File.Exists(input))game.Import(input,report,CancellationToken.None);
                else if(game.LegacyResources(input)!=null)game.Migrate(input,report,CancellationToken.None);
                else if(File.Exists(Path.Combine(input,"default.xex")))game.ImportFolder(input,report,CancellationToken.None);
                else {
                    Progress(0.02,"Looking for the package");
                    var found=Outrun.Setup.PortableGame.FindPackages(input,true,CancellationToken.None);
                    if(found.Count==0)return WrongInput("No OutRun Online Arcade package (title 58410968, version 0.0.1.5) was found in this folder.");
                    game.Import(found[0],report,CancellationToken.None);
                }
                if(!game.Ready()){Console.Error.WriteLine("The imported game files could not be verified.");return Failed;}
                WriteDisplaySettings(game);
                if(last<100)Progress(1,"Ready to play");return 0;
            }catch(InvalidDataException ex){return WrongInput(ex.Message);}
        }
        // resources\pc-settings.toml, when it doesn't exist yet: the game's own first line and defaults
        // (src/pc_settings_store.cpp), so RecompLauncher's settings rows edit a file the game reads as its
        // own. (Without that first line a Direct3D 12 pick reads as an old file's default and is ignored.)
        static void WriteDisplaySettings(Outrun.Setup.PortableGame game) {
            string path=Path.Combine(game.Resources,"pc-settings.toml");
            if(File.Exists(path))return;
            File.WriteAllText(path,Outrun.Setup.PortableGame.NewDisplaySettings);
        }
        internal static int Play(Outrun.Setup.PortableGame game) {
            game.Recover();
            if(!game.Ready()){Console.Error.WriteLine("The game files are not imported yet.");return NotImported;}
            if(!File.Exists(Path.Combine(game.Resources,"outrun.exe"))){Console.Error.WriteLine("resources\\outrun.exe is missing.");return RuntimeMissing;}
            int code=0;var seen=new System.Collections.Generic.HashSet<int>();
            Process current=game.Launch();
            while(current!=null) {
                using(current) {
                    if(!seen.Add(current.Id))break;
                    try{var handle=current.Handle;}catch(InvalidOperationException){}catch(System.ComponentModel.Win32Exception){}
                    current.WaitForExit();
                    try{code=current.ExitCode;}catch(InvalidOperationException){}catch(System.ComponentModel.Win32Exception){}
                }
                current=game.RunningGame();
            }
            return code;
        }
    }
}
