using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Outrun.Setup {
    // The launcher window: Day coast or City night (LauncherLook in LauncherArt.cs, docs/LAUNCHER-LOOK.md). One card with three
    // views: add the game, the import, and ready to play with the settings.
    internal sealed class ImportForm:Form {
        readonly PortableGame game;
        readonly LauncherLook look=LauncherLook.Current;Bitmap picture;
        readonly ArcadeButton browse=new ArcadeButton(),play=new ArcadeButton(),cancel=new ArcadeButton();
        readonly LookLabel status=new LookLabel(),statusTitle=new LookLabel(),version=new LookLabel(),note=new LookLabel(),extras=new LookLabel(),task=new LookLabel(),percent=new LookLabel();
        readonly LookLink details=new LookLink();
        readonly PackagePanel drop=new PackagePanel();
        readonly ToolTip tips=new ToolTip();
        readonly ImportProgress progress=new ImportProgress();
        readonly ImportSteps steps=new ImportSteps();
        readonly RowCheck fullscreen=new RowCheck(),desktop=new RowCheck(),wheel=new RowCheck();
        readonly RowButton language=new RowButton(),saves=new RowButton(),c2c=new RowButton(),outrun2=new RowButton();
        bool startedFullscreen;  // as the game starts now (pc-settings.toml / outrun.toml)
        // Game language rows: the Xbox 360 language ids the game's files hold (PortableGame.LanguageIds).
        static readonly int[] LanguageRows={1,3,5,4,6};
        static readonly string[] LanguageNames={"English","Deutsch","Espa\u00F1ol","Fran\u00E7ais","Italiano"};
        static readonly string[] LanguageMenu={"English","Deutsch (German)","Espa\u00F1ol (Spanish)","Fran\u00E7ais (French)","Italiano (Italian)"};
        int languageRow;
        enum View{Add,Work,Ready}
        View view;
        CancellationTokenSource cancellation;bool busy,closeRequested,preview,ready,acceptReports,failed;
        readonly string initial;
        string userData,problem;
        // Every control's place in LauncherLook's units; the views share the card.
        internal ImportForm(PortableGame game,string input=null,bool preview=false) {
            this.game=game;initial=input;this.preview=preview;
            SuspendLayout();Text="OutRun Online Arcade";AutoScaleDimensions=new SizeF(96,96);AutoScaleMode=AutoScaleMode.Dpi;DoubleBuffered=true;
            Font=new Font("Segoe UI",10);BackColor=look.Card;ForeColor=look.Ink;
            ClientSize=new Size(LauncherLook.Width,LauncherLook.Height);FormBorderStyle=FormBorderStyle.FixedDialog;MaximizeBox=false;StartPosition=FormStartPosition.CenterScreen;
            try{Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);}catch(ArgumentException){}
            bool night=look.Night;int x=look.CardBox.X+28,w=look.CardBox.Width-56;
            Put(statusTitle,"Add your game",Face.Title,night?24:27,look.Ink,new Rectangle(x,night?168:58,w,34));statusTitle.Shrink=true;
            Put(version,(night?"Version ":"v")+GameVersion(),Face.Text,14,look.Faint,night?new Rectangle(x,592,w,20):new Rectangle(x+w-64,65,64,22));version.Across=night?StringAlignment.Center:StringAlignment.Far;version.BringToFront();
            Put(status,"",Face.Text,15,look.Soft,new Rectangle(x,night?200:97,w,46));status.Wrap=true;
            // Add the game.
            drop.Look=look;drop.Prompt="Drop your Xbox 360 package here";drop.BackColor=look.Card;Place(drop,new Rectangle(x,night?242:147,w,night?96:146));drop.Units=night?96:146;drop.AccessibleName=drop.Prompt;Controls.Add(drop);
            browse.Look=look;browse.Text="Browse";browse.AccessibleName="Browse for your game package";browse.BackColor=look.Zone;browse.Units=night?32:42;browse.Bounds=new Rectangle(w/2-54,night?60:92,108,browse.Units);drop.Controls.Add(browse);
            Put(note,"Your original file is never changed.",Face.Text,14,look.Faint,new Rectangle(x,night?338:296,w,18));note.Across=StringAlignment.Center;
            details.Look=look;details.Text="View details";details.BackColor=look.Card;details.Units=20;details.Bounds=note.Bounds;details.Visible=false;Controls.Add(details);
            details.LinkClicked+=(s,e)=>MessageBox.Show(this,problem??status.Text,"OutRun setup",MessageBoxButtons.OK,MessageBoxIcon.Information);
            // The import.
            Put(task,"",Face.Value,17,look.Ink,new Rectangle(x,night?246:148,w-76,30));
            Put(percent,"",Face.Title,night?25:27,look.Accent,new Rectangle(x+w-76,night?242:144,76,34));percent.Across=StringAlignment.Far;
            progress.Track=look.Track;progress.Bar=look.Accent;progress.BackColor=look.Card;progress.Bounds=new Rectangle(x,night?280:184,w,14);Controls.Add(progress);
            steps.Look=look;steps.BackColor=look.Card;steps.Bounds=new Rectangle(x,night?304:216,w,102);steps.Units=102;Controls.Add(steps);
            cancel.Look=look;cancel.Outline=true;cancel.Text="Cancel";cancel.BackColor=look.Card;cancel.Units=44;cancel.Bounds=new Rectangle(x,night?420:340,w,44);Controls.Add(cancel);
            // The settings.
            startedFullscreen=fullscreen.Checked=game.Fullscreen;wheel.Checked=game.Wheel;
            Row(fullscreen,night?"Fullscreen":"Screen","Start in fullscreen","Use the whole display when you play. Off: a window.");fullscreen.On="Fullscreen";fullscreen.Off="Window";
            Row(desktop,"Desktop shortcut","Create desktop shortcut","Puts a shortcut on your desktop when you click Play. You can also play from this folder.");
            // Steering wheel (pc-settings.toml outrun_wheel, src/wheel_input.h): off unless ticked here.
            Row(wheel,"Steering wheel","Steering wheel","Thrustmaster T598 and TH8A, with force feedback. Off by default.");
            Row(language,"Language","Game language","Menus, text and voices. English is the default.");
            Row(saves,"Save folder","Save and user data folder",null);
            // Courses from the player's own Coast 2 Coast and Xbox OutRun 2 copies (ExtraCoursesForm; docs/EXTRA-COURSES.md): one row
            // for each game, with what it adds. On the first screen they only show what can come after the game itself.
            Put(extras,"",Face.Title,night?14:15,look.Ink,new Rectangle(x,0,w,20));extras.Shrink=true;
            Row(c2c,"Coast 2 Coast","Coast 2 Coast","Optional: 15 OutRun 2 courses, 30 courses in reverse and 21 songs from your own copy of OutRun 2006: Coast 2 Coast, for PC or the original Xbox.");
            Row(outrun2,"OutRun 2","OutRun 2","Optional: 4 Scud Race and 3 Daytona courses and 2 songs from your own copy of OutRun 2 for the original Xbox.");
            SetLanguageRow(Math.Max(0,Array.IndexOf(LanguageRows,game.Language)));
            play.Look=look;play.Primary=true;play.Text=night?"Play":"PLAY";play.AccessibleName="Play";play.BackColor=look.Card;play.Units=night?94:98;play.Bounds=new Rectangle(x,night?488:506,w,play.Units);Controls.Add(play);
            play.Font=new Font("Segoe UI",24,FontStyle.Bold|FontStyle.Italic);
            play.Enabled=false;cancel.Enabled=false;AcceptButton=play;
            Tabs(browse,cancel);foreach(var row in Rows().Concat(Extras()))Tabs(row);Tabs(details,play);
            language.Click+=(s,e)=>OpenMenu(language,LanguageItems());saves.Click+=(s,e)=>OpenMenu(saves,SaveItems());
            browse.Click+=async(s,e)=>{using(var dialog=new OpenFileDialog{Title="Choose OutRun Online Arcade's original Xbox 360 package",Filter="Xbox 360 package|*.*",RestoreDirectory=true})if(dialog.ShowDialog(this)==DialogResult.OK)await SelectInput(dialog.FileName);};
            foreach(var row in Extras()){int at=Array.IndexOf(Extras(),row);row.Click+=(s,e)=>{if(busy||!ready)return;using(var dialog=new ExtraCoursesForm(game,false,ChosenLanguage,at))dialog.ShowDialog(this);ShowExtra();};}
            cancel.Click+=(s,e)=>{if(cancellation!=null){cancel.Enabled=false;task.Text="Cancelling";cancellation.Cancel();}};
            userData=game.UserData;ShowUserData(userData);
            play.Click+=(s,e)=>{try{game.SetUserData(userData);game.SetLanguage(ChosenLanguage);game.SetWheel(wheel.Checked);if(fullscreen.Checked!=startedFullscreen)game.SetFullscreen(fullscreen.Checked);game.ApplyExtras(false,desktop.Checked);game.Launch();Close();}catch(Exception ex){SetStatus("Couldn't start the game",ex.Message,true);}};
            SetStatus("Add your game",AddHelp,false);Arrange(View.Add);
            EnableDrop(this);
            FormClosing+=(s,e)=>{if(busy){closeRequested=true;if(cancellation!=null)cancellation.Cancel();e.Cancel=true;}};
            Shown+=async(s,e)=>{
                if(this.preview)return;
                busy=true;ShowTask("Checking game files",-1,-1);ApplyReady(false);SetStatus("Starting up","Looking for your game files.",false);
                bool checkFailed=false;
                try{ready=await Task.Run(()=>game.Ready());}catch(Exception ex){checkFailed=true;SetStatus("Couldn't check game files",ex.Message,true);}finally{busy=false;ApplyReady(ready);}
                if(closeRequested){Close();return;}if(ready||checkFailed)return;Settled();
                if(initial!=null){await SelectInput(initial);return;}
                try {
                    var old=game.NearbyLegacy();if(old.Count>0){string chosen=Choose(old,"Reuse an existing OutRun installation?");if(chosen!=null){await Run(()=>game.Migrate(chosen,Report,cancellation.Token));return;}}
                    await Find(game.Root,false);
                }catch(Exception ex){SetStatus("Couldn't find a package",ex.Message,true);}
            };
            ResumeLayout(false);PerformLayout();
        }
        protected override bool ShowWithoutActivation{get{return preview;}}  // (--render-preview must not take the focus)
        const string AddHelp="All you need is your own copy of OutRun Online Arcade.",Untouched="Your original file is never changed.";
        static string GameVersion(){return PortableGame.Version();}
        void Put(LookLabel label,string text,Face face,float px,Color tone,Rectangle bounds){label.Look=look;label.Text=text;label.Face=face;label.Px=px;label.Tone=tone;label.BackColor=look.Card;label.Units=bounds.Height;label.Bounds=bounds;Controls.Add(label);}
        void Row(Control row,string text,string name,string tip) {
            row.Text=text;row.AccessibleName=name;row.BackColor=look.Card;row.Font=new Font("Segoe UI",11);if(tip!=null)tips.SetToolTip(row,tip);
            var button=row as RowButton;if(button!=null)button.Look=look;var check=row as RowCheck;if(check!=null)check.Look=look;Controls.Add(row);
        }
        int tab;
        void Tabs(params Control[] controls){foreach(var c in controls)c.TabIndex=tab++;}
        Control[] Rows(){return look.Night?new Control[]{fullscreen,desktop,wheel,language,saves}:new Control[]{fullscreen,language,wheel,desktop,saves};}
        RowButton[] Extras(){return new[]{c2c,outrun2};}
        // Places are in units (96 dpi); the window itself is scaled once, by Windows' text size.
        float Scaling{get{return ClientSize.Width/(float)LauncherLook.Width;}}
        void Place(Control c,Rectangle units){float s=Scaling;c.Bounds=new Rectangle((int)Math.Round(units.X*s),(int)Math.Round(units.Y*s),(int)Math.Round(units.Width*s),(int)Math.Round(units.Height*s));}
        void Arrange(View next) {
            view=next;bool night=look.Night;int x=look.CardBox.X+28,w=look.CardBox.Width-56,top,row;
            SuspendLayout();
            Control[] shown=next==View.Ready?Rows():next==View.Add?new Control[]{language,saves}:new Control[0];
            int low;  // (the optional rows: two lines)
            if(next==View.Ready){top=night?160:143;row=night?32:42;low=night?39:50;}else{top=night?356:316;row=night?29:37;low=night?39:46;}
            foreach(var c in Rows()) {
                int i=Array.IndexOf(shown,c);c.Visible=i>=0;if(i<0)continue;
                var button=c as RowButton;if(button!=null)button.Units=row;var check=c as RowCheck;if(check!=null)check.Units=row;Place(c,new Rectangle(x,top+i*row,w,row));
            }
            int under=top+shown.Length*row+(night?4:next==View.Ready?12:6);
            extras.Visible=next!=View.Work;Place(extras,new Rectangle(x,under,w,20));
            foreach(var c in Extras()){c.Visible=next!=View.Work;c.Units=low;Place(c,new Rectangle(x,under+20+Array.IndexOf(Extras(),c)*low,w,low));}
            // (Nothing to play yet: the button is lower, to make room.)
            int start=next==View.Add?(night?523:524):night?488:506;play.Units=(night?582:604)-start;play.Px=play.Units<80?42:0;Place(play,new Rectangle(x,start,w,play.Units));
            drop.Visible=next==View.Add;note.Visible=next==View.Add&&!failed;task.Visible=percent.Visible=progress.Visible=next==View.Work;
            steps.Visible=next==View.Work&&steps.Step>=0;cancel.Visible=next==View.Work&&cancel.Enabled;
            // At night the ready card has no room for a heading: its line is under the settings.
            statusTitle.Visible=!(night&&next==View.Ready);
            int lines=night&&next==View.Ready&&failed?38:night&&next==View.Add?41:46;
            Place(status,new Rectangle(x,night?(next==View.Ready?(failed?423:438):200):97,w,lines));status.Units=lines;
            details.Visible=failed&&next!=View.Work;details.Units=next==View.Ready?20:18;Place(details,new Rectangle(x,next==View.Ready?(night?461:485):night?338:296,w,details.Units));
            bool showVersion;using(var g=CreateGraphics())using(var font=look.Type(Face.Title,27,statusTitle.Text))showVersion=night||LauncherLook.Wide(g,statusTitle.Text,font)<w-70;
            version.Visible=showVersion;
            // By day the version sits at the heading's right end: the heading stops before it (overlapping labels hide each other).
            // (showVersion, not version.Visible: that reads false until the window is shown.)
            Place(statusTitle,new Rectangle(x,night?168:58,!night&&showVersion?w-70:w,34));
            ResumeLayout(false);
        }
        protected override void OnPaintBackground(PaintEventArgs e) {
            if(ClientSize.Width<1||ClientSize.Height<1)return;
            if(picture==null||picture.Size!=ClientSize){if(picture!=null)picture.Dispose();picture=look.Paint(ClientSize);}
            e.Graphics.DrawImage(picture,e.ClipRectangle,e.ClipRectangle,GraphicsUnit.Pixel);
        }
        protected override void Dispose(bool disposing){if(disposing){tips.Dispose();if(picture!=null)picture.Dispose();if(menu!=null)menu.Dispose();}base.Dispose(disposing);}
        void SetStatus(string title,string message,bool error) {
            failed=error;problem=error?title+"\n\n"+message:null;statusTitle.Text=title;statusTitle.Tone=error?look.Accent:look.Ink;
            status.Text=error&&look.Night&&view==View.Ready?title+": "+message:message;status.Tone=error?look.Ink:look.Soft;status.Ticked=!error&&message==ReadyText;
            status.AccessibleDescription=message;tips.SetToolTip(status,message);drop.Failed=error;drop.Invalidate();Arrange(view);
        }
        const string ReadyText="Game files ready";
        void ShowUserData(string path){userData=path;saves.Value=game.IsDefaultUserData(path)?"Default":FolderName(path);saves.AccessibleDescription=path;tips.SetToolTip(saves,path);}
        static string FolderName(string path){string name=Path.GetFileName(path.TrimEnd('\\','/'));return name.Length>0?name:path;}
        bool c2cAdded,outrun2Added;
        void ShowExtra() {
            try{c2cAdded=game.ExtraCoursesPresent();outrun2Added=game.XboxCoursesPresent();}catch(Exception){}
            ExtraRowTexts();
        }
        // (In the game's language, as the window they open.)
        void ExtraRowTexts() {
            Func<string,string> say=t=>ExtraTexts.In(ChosenLanguage,t);
            extras.Text=say("Extra courses (optional)");c2c.Note=say("15 OutRun 2 courses, 30 in reverse, 21 songs");outrun2.Note=say("4 Scud Race and 3 Daytona courses, 2 songs");
            c2c.Value=say(c2cAdded?"Added":"Not added");outrun2.Value=say(outrun2Added?"Added":"Not added");
        }
        void SetLanguageRow(int row){languageRow=row;language.Value=LanguageNames[row];ExtraRowTexts();}
        // The menus of Language and Save folder, under their rows.
        ContextMenuStrip menu;
        void OpenMenu(Control row,ToolStripItem[] items) {
            if(menu!=null)menu.Dispose();menu=new ContextMenuStrip{Renderer=new LookMenuRenderer(look),BackColor=look.Zone,ForeColor=look.Ink,Font=new Font("Segoe UI",10.5f),ShowImageMargin=false,ShowCheckMargin=true};
            menu.Items.AddRange(items);menu.Show(row,new Point(row.Width-menu.PreferredSize.Width,row.Height));
        }
        ToolStripItem[] LanguageItems() {
            var items=new ToolStripItem[LanguageRows.Length];
            for(int i=0;i<items.Length;i++){int row=i;var item=new ToolStripMenuItem(LanguageMenu[i]){Checked=i==languageRow};item.Click+=(s,e)=>SetLanguageRow(row);items[i]=item;}
            return items;
        }
        ToolStripItem[] SaveItems() {
            bool isDefault=game.IsDefaultUserData(userData);
            var standard=new ToolStripMenuItem("Default (in this game's folder)"){Checked=isDefault};standard.Click+=(s,e)=>{ShowUserData(game.DefaultUserData);if(failed)Settled();};
            var other=new ToolStripMenuItem("Choose another folder..."){Checked=!isDefault};other.Click+=(s,e)=>ChooseUserData();
            return new ToolStripItem[]{standard,other,new ToolStripSeparator(),new ToolStripMenuItem(Short(userData)){Enabled=false,ToolTipText=userData},new ToolStripMenuItem("Existing saves are copied, never moved."){Enabled=false}};
        }
        static string Short(string path){return path.Length<=54?path.Replace("&","&&"):(path.Substring(0,18)+"\u2026"+path.Substring(path.Length-35)).Replace("&","&&");}
        void ChooseUserData() {
            using(var dialog=new FolderBrowserDialog{Description="Choose where OutRun keeps saves and user data",ShowNewFolderButton=true}) {
                try{if(Directory.Exists(userData))dialog.SelectedPath=userData;}catch(ArgumentException){}
                if(dialog.ShowDialog(this)!=DialogResult.OK)return;
                try{ShowUserData(PortableGame.CheckUserDataFolder(dialog.SelectedPath,game.Resources,game.DefaultUserData));if(failed)Settled();}catch(Exception ex){SetStatus("Choose another save folder",ex.Message,true);}
            }
        }
        // The usual texts again, after a problem is out of the way.
        void Settled(){if(ready)SetStatus("Ready to play",ReadyText,false);else SetStatus("Add your game",AddHelp,false);}
        void EnableDrop(Control control){control.AllowDrop=true;control.DragEnter+=(s,e)=>{if(!busy&&browse.Enabled&&e.Data.GetDataPresent(DataFormats.FileDrop)){e.Effect=DragDropEffects.Copy;drop.DragActive=drop.Visible;drop.Invalidate();}};control.DragLeave+=(s,e)=>{drop.DragActive=false;drop.Invalidate();};control.DragDrop+=async(s,e)=>{drop.DragActive=false;drop.Invalidate();if(busy||!browse.Enabled||!e.Data.GetDataPresent(DataFormats.FileDrop))return;var paths=(string[])e.Data.GetData(DataFormats.FileDrop);if(paths.Length!=1){SetStatus("Choose one package","Drop one package or folder at a time.",true);return;}await SelectInput(paths[0]);};foreach(Control child in control.Controls)EnableDrop(child);}
        internal void RefreshReady(){ApplyReady(game.Ready());}
        void ApplyReady(bool isReady) {
            ready=isReady;browse.Enabled=!busy&&!ready;play.Enabled=c2c.Enabled=outrun2.Enabled=!busy&&ready;fullscreen.Enabled=desktop.Enabled=language.Enabled=wheel.Enabled=saves.Enabled=!busy;
            view=busy?View.Work:ready?View.Ready:View.Add;
            if(ready){progress.Value=100;ShowExtra();SetStatus("Ready to play",ReadyText,false);}else Arrange(view);
            if(!busy)ActiveControl=ready?play:browse;  // (Enter plays, or opens Browse)
        }
        void ShowTask(string text,int step,int value){task.Text=text;steps.Step=step;progress.Indeterminate=value<0;if(value>=0)progress.Value=value;percent.Text=value<0?"":value+"%";}
        void Report(int value,string text) {
            if(IsDisposed||!IsHandleCreated)return;
            BeginInvoke((Action)(()=>{if(!acceptReports||!busy||cancellation==null||cancellation.IsCancellationRequested)return;cancel.Enabled=value<95;ShowTask(value>=95?"Final check":"Copying game files",value>=95?2:1,value);if(statusTitle.Text!="Importing")SetStatus("Importing",Untouched,false);else Arrange(view);}));
        }
        Task Run(Action operation,string title="Checking the package"){return Work(operation,title,true);}
        // package: with an import's three steps; else only a search.
        async Task Work(Action operation,string title,bool package) {
            if(busy)return;busy=true;acceptReports=true;cancellation=new CancellationTokenSource();cancel.Enabled=true;ShowTask(title,package?0:-1,-1);ApplyReady(false);SetStatus(package?"Importing":"Looking for your game",Untouched,false);
            try{await Task.Run(operation);}catch(OperationCanceledException){acceptReports=false;SetStatus("Import cancelled","Choose a package when you're ready.",false);}catch(Exception ex){acceptReports=false;SetStatus("Couldn't import this package",ex.Message,true);}
            acceptReports=false;bool installed=false;
            try{installed=await Task.Run(()=>game.Ready());}catch(Exception ex){SetStatus("Couldn't verify game files",ex.Message,true);}
            finally{busy=false;cancel.Enabled=false;cancellation.Dispose();cancellation=null;progress.Indeterminate=false;ApplyReady(installed);if(closeRequested)Close();}
        }
        async Task Find(string folder,bool nested) {
            List<string> choices=null;await Work(()=>{choices=PortableGame.FindPackages(folder,nested,cancellation.Token);},"Checking this folder",false);
            if(choices==null||closeRequested)return;if(choices.Count==0){if(nested)SetStatus("No game package found","That folder has no original Xbox 360 package of OutRun Online Arcade.",true);else if(!failed)Settled();return;}
            string chosen=choices.Count==1?choices[0]:Choose(choices,"Choose a compatible OutRun package");if(chosen!=null)await SelectInput(chosen);else Settled();
        }
        async Task SelectInput(string path) {
            if(busy||ready)return;
            try {
                // (One of the other two games first: it has its place, but later.)
                if(Directory.Exists(path)?Or2Courses.IsFolder(path):XboxImage.IsXboxDisc(path)){SetStatus("Add OutRun Online Arcade first","Choose its Xbox 360 package. Coast 2 Coast and OutRun 2 come after it.",true);return;}
                if(Directory.Exists(path)){string old=game.LegacyResources(path);if(old!=null){await Run(()=>game.Migrate(old,Report,cancellation.Token));return;}await Find(path,true);return;}
                await Run(()=>game.Import(path,Report,cancellation.Token));
            }catch(Exception ex){SetStatus("Couldn't open this package",ex.Message,true);}
        }
        string Choose(List<string> paths,string title) {
            using(var dialog=new Form{Text=title,ClientSize=new Size(700,300),StartPosition=FormStartPosition.CenterParent,MinimizeBox=false,MaximizeBox=false,Font=Font,AutoScaleMode=AutoScaleMode.Dpi}) {
                var list=new ListBox{Dock=DockStyle.Fill,HorizontalScrollbar=true};list.Items.AddRange(paths.ToArray());list.SelectedIndex=0;
                var buttons=new FlowLayoutPanel{Dock=DockStyle.Bottom,Height=48,FlowDirection=FlowDirection.RightToLeft};
                var okay=new Button{Text="Use selected",Width=140,Height=36,DialogResult=DialogResult.OK};var back=new Button{Text="Cancel",Width=100,Height=36,DialogResult=DialogResult.Cancel};buttons.Controls.Add(okay);buttons.Controls.Add(back);dialog.Controls.Add(list);dialog.Controls.Add(buttons);dialog.AcceptButton=okay;dialog.CancelButton=back;
                return dialog.ShowDialog(this)==DialogResult.OK?(string)list.SelectedItem:null;
            }
        }
        // --render-preview: the window in each state, without a game.
        internal void Preview(string state) {
            if(state=="complete"||state=="ready"||state=="problem"){ApplyReady(true);if(state=="problem")SetStatus("Couldn't start the game","Windows can't find resources\\outrun.exe. Extract the whole ZIP again.",true);return;}
            if(state=="validation"||state=="progress") {
                busy=true;ApplyReady(false);cancel.Enabled=true;if(state=="progress")ShowTask("Copying game files",1,67);else ShowTask("Checking the package",0,-1);
                SetStatus("Importing",Untouched,false);busy=false;return;
            }
            ApplyReady(false);Settled();
            if(state=="error")SetStatus("Couldn't import this package","Choose OutRun Online Arcade version 0.0.1.5. Your original package has not been changed.",true);
        }
        int ChosenLanguage{get{return LanguageRows[languageRow];}}
        internal bool PlayEnabled {get{return play.Enabled;}}
        internal bool BrowseEnabled {get{return browse.Enabled;}}
        internal bool ExtraEnabled {get{return c2c.Enabled&&outrun2.Enabled;}}
    }
}
