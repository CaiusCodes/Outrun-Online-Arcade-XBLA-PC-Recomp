using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

// Launcher > Coast 2 Coast / OutRun 2 (docs/EXTRA-COURSES.md): adds or removes courses from the player's own copies of other
// games (PortableGame). One card a game: the OutRun 2 stages, and stages in reverse, from OutRun 2006: Coast 2 Coast (the PC
// version's folder or a disc image of the original Xbox version), and Scud Race and Daytona from a disc image of OutRun 2 for the
// original Xbox. Each card leaves the other's courses alone.
// Kept short on purpose (j, 2 January 2027): what a game adds, the buttons, and one line at the bottom. A card says more only when
// something needs the player: a copy that can't be used, or one that has to be chosen or added again. The rest is in the README.
// Same look as the setup screen, by day and by night (LauncherLook): functional labels only. C# 5 (the .NET Framework compiler).
// The texts here are the English ones; the window shows them in the game's language (ExtraTexts.cs).
namespace Outrun.Setup {
    internal sealed class CourseSource {
        internal string Title,Name,About;                            // (About in English; shown with ExtraTexts.Say)
        internal Browse[] Browse;                                    // the kinds of copy, from left to right
        internal Func<string,string> Check;                          // null when the place can be used, else why not
        internal Func<string> Saved;
        internal Func<int> Installed;internal Func<bool> Present;
        internal Action<string,Action<int,string>,CancellationToken> Import;internal Action Remove;
        internal Func<string> Missing;                               // what the copy added doesn't have, or null
    }
    internal sealed class Browse {
        internal string Text;
        internal Func<IWin32Window,string,string> Pick;             // the dialog: the place picked, or null
    }
    internal sealed class ExtraCoursesForm:Form {
        internal const int Wide=560,Edge=20;
        readonly bool preview;readonly CourseBox[] boxes;readonly LauncherLook look=LauncherLook.Current;
        readonly ArcadeButton close=new ArcadeButton();readonly Label foot=new Label();readonly int top,footHigh;
        bool busy,closeRequested;CancellationTokenSource cancellation;
        // `language`: the one chosen in the setup screen, which may not be saved yet; 0: the saved one.
        // `at`: the card to start at (0 Coast 2 Coast, 1 OutRun 2).
        internal ExtraCoursesForm(PortableGame game,bool preview=false,int language=0,int at=0) {
            this.preview=preview;ExtraTexts.Language=language!=0?language:game.Language;
            Confirm=text=>MessageBox.Show(this,text,Text,MessageBoxButtons.YesNo,MessageBoxIcon.Question,MessageBoxDefaultButton.Button2)==DialogResult.Yes;
            SuspendLayout();Text=ExtraTexts.Say("Extra courses");AutoScaleDimensions=new SizeF(96,96);AutoScaleMode=AutoScaleMode.Dpi;
            Font=new Font("Segoe UI",10);BackColor=look.Card;ForeColor=look.Ink;
            FormBorderStyle=FormBorderStyle.FixedDialog;MaximizeBox=false;MinimizeBox=false;ShowInTaskbar=false;StartPosition=FormStartPosition.CenterParent;
            try{Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);}catch(ArgumentException){}
            var c2c=new CourseSource{Title="OutRun 2006: Coast 2 Coast",Name="Coast 2 Coast",About="15 OutRun 2 courses, reverse courses and 21 songs",
                Browse=new[]{new Browse{Text=ExtraTexts.Say("PC folder"),Pick=PickFolder},new Browse{Text="Xbox .iso",Pick=(owner,last)=>PickImage(owner,last,"OutRun 2006: Coast 2 Coast")}},
                Check=path=>Or2Courses.CheckSource(path)??TooLong(PortableGame.CheckExtraPlace,path),Missing=game.ReverseMissing,
                Saved=()=>game.ExtraC2cFolder,Installed=game.ExtraCoursesInstalled,Present=game.ExtraCoursesPresent,
                Import=(path,report,token)=>game.ImportExtraCourses(path,report,token),Remove=game.RemoveExtraCourses};
            var xbox=new CourseSource{Title="OutRun 2",Name="OutRun 2",About="4 Scud Race and 3 Daytona courses, 2 songs",
                Browse=new[]{new Browse{Text="Xbox .iso",Pick=(owner,last)=>PickImage(owner,last,"OutRun 2")}},
                Check=path=>Or2XboxCourses.CheckSource(path)??TooLong(PortableGame.CheckExtraImageValue,path),Missing=()=>null,
                Saved=()=>game.ExtraOr2Image,Installed=game.XboxCoursesInstalled,Present=game.XboxCoursesPresent,
                Import=(path,report,token)=>game.ImportXboxCourses(path,report,token),Remove=game.RemoveXboxCourses};
            string intro=ExtraTexts.Say("Optional. Add courses from your own copy of either game."),note=ExtraTexts.Say("Songs play from your copy, so keep it where it is.\nPlayStation 2 and PSP versions aren't supported.");
            int high=look.High(Face.Text,14,intro,Wide),button=Math.Max(CourseBox.Fit(look,ExtraTexts.Say("Close")),CourseBox.Fit(look,ExtraTexts.Say("Cancel")));
            Controls.Add(new Label{UseMnemonic=false,Text=intro,Font=look.Points(Face.Text,14,intro),ForeColor=look.Ink,Bounds=new Rectangle(Edge-3,14,Wide+6,high)});top=high+24;
            boxes=new[]{new CourseBox(this,c2c),new CourseBox(this,xbox)};Controls.AddRange(boxes);
            footHigh=Math.Max(36,look.High(Face.Text,12,note,Wide-button-20));
            foot.UseMnemonic=false;foot.Text=note;foot.Font=look.Points(Face.Text,12,note);foot.ForeColor=look.Faint;foot.TextAlign=ContentAlignment.MiddleLeft;foot.Bounds=new Rectangle(Edge-3,0,Wide-button-14,footHigh);Controls.Add(foot);
            CourseBox.Style(look,close,ExtraTexts.Say("Close"),new Rectangle(Edge+Wide-button,0,button,36),false);Controls.Add(close);
            CancelButton=close;close.DialogResult=DialogResult.None;  // (or a click on Cancel would also close the window)
            close.Click+=(s,e)=>{if(busy){if(cancellation!=null){close.Enabled=false;foreach(var box in boxes)box.Cancelling();cancellation.Cancel();}return;}Close();};
            FormClosing+=(s,e)=>{if(busy){closeRequested=true;if(cancellation!=null)cancellation.Cancel();e.Cancel=true;}};
            foreach(var box in boxes)box.ShowSaved();
            Arrange();ResumeLayout(false);PerformLayout();
            ActiveControl=boxes[at].First;
        }
        // The cards under each other, and the window as high as they need.
        internal void Arrange() {
            if(boxes==null)return;
            float k=boxes[0].Width/(float)Wide;int y=top;Func<float,int> at=v=>(int)Math.Round(v*k);
            foreach(var box in boxes){box.Location=new Point(at(Edge),at(y));y+=box.Units+10;}
            y+=4;foot.Top=at(y);close.Top=at(y+(footHigh-36)/2f);ClientSize=new Size(at(Wide+2*Edge),at(y+footHigh+14));
        }
        protected override void Dispose(bool disposing){ExtraTexts.Language=1;base.Dispose(disposing);}  // (the rest of Setup is in English)
        // (--render-preview must not take the focus.)
        protected override bool ShowWithoutActivation{get{return preview;}}
        internal bool Busy{get{return busy;}}
        internal Func<string,bool> Confirm;  // the question before Remove (ExtraCoursesTests answers it itself)
        static string TooLong(Action<string> check,string path){try{check(path);return null;}catch(IOException ex){return ex.Message;}}
        static string PickFolder(IWin32Window owner,string last) {
            using(var dialog=new FolderBrowserDialog{Description=ExtraTexts.Say("Choose your OutRun 2006: Coast 2 Coast PC folder (the one with Stage and Scripts)"),ShowNewFolderButton=false}) {
                try{if(last!=null&&Directory.Exists(last))dialog.SelectedPath=last;}catch(ArgumentException){}
                return dialog.ShowDialog(owner)==DialogResult.OK?dialog.SelectedPath:null;
            }
        }
        static string PickImage(IWin32Window owner,string last,string game) {
            using(var dialog=new OpenFileDialog{Title=ExtraTexts.Say("Choose the disc image of your own copy of {0} for the original Xbox",game),Filter=ExtraTexts.Say("Disc image")+" (*.iso)|*.iso|"+ExtraTexts.Say("All files")+" (*.*)|*.*",RestoreDirectory=true}) {
                try{if(last!=null&&File.Exists(last))dialog.InitialDirectory=Path.GetDirectoryName(last);}catch(ArgumentException){}
                return dialog.ShowDialog(owner)==DialogResult.OK?dialog.FileName:null;
            }
        }
        // Runs one card's work in the background. Only one at a time: the other card waits.
        internal async Task Run(CourseBox box,Action<Action<int,string>,CancellationToken> work,string title,bool canCancel) {
            busy=true;cancellation=new CancellationTokenSource();var token=cancellation.Token;
            close.Text=ExtraTexts.Say("Cancel");close.Enabled=canCancel;ActiveControl=close;box.Work(title);
            foreach(var one in boxes){if(one!=box)one.ShowSaved();one.Gate();}  // (what the other card said about an earlier choice goes)
            Action<int,string> report=(value,text)=>{
                if(IsDisposed||!IsHandleCreated)return;
                BeginInvoke((Action)(()=>{if(!busy)return;box.At(value);if(!token.IsCancellationRequested)close.Enabled=canCancel&&value<95;}));
            };
            string problem=null;bool error=false;
            try{await Task.Run(()=>work(report,token));}
            catch(OperationCanceledException){problem=ExtraTexts.Say("Cancelled")+". "+ExtraTexts.Say("Nothing was changed.");}
            catch(Exception ex){problem=ExtraTexts.Say("Couldn't finish")+". "+ex.Message;error=true;}
            finally{busy=false;cancellation.Dispose();cancellation=null;}
            if(closeRequested){Close();return;}
            close.Text=ExtraTexts.Say("Close");close.Enabled=true;
            box.ShowSaved();if(problem!=null)box.Tell(problem,error);
            foreach(var one in boxes)one.Gate();
            ActiveControl=box.First;
        }
    }

    // One game: what it adds, and under that the choice of a copy, the work, or the copy added.
    internal sealed class CourseBox:Panel {
        const int Lead=3,Pad=18,Inside=ExtraCoursesForm.Wide-2*Pad,Row=34;
        readonly LauncherLook look=LauncherLook.Current;readonly ExtraCoursesForm form;readonly CourseSource source;readonly int aboutHigh;
        string copy,task="";bool added,present,working,redo;  // (redo: the copy has to be added again, and it is still there)
        readonly LookLabel mark=new LookLabel();readonly Label message=new Label(),name=new Label(),percent=new Label();readonly ToolTip tip=new ToolTip();
        readonly ImportProgress progress=new ImportProgress();ContextMenuStrip menu;
        readonly ArcadeButton[] browse;readonly ArcadeButton again=new ArcadeButton(),change=new ArcadeButton(),remove=new ArcadeButton();
        internal int Units{get;private set;}
        internal CourseBox(ExtraCoursesForm form,CourseSource source) {
            this.form=form;this.source=source;BackColor=look.Card;DoubleBuffered=true;Size=new Size(ExtraCoursesForm.Wide,112);
            string about=ExtraTexts.Say(source.About),done=ExtraTexts.Say("Added");int markWide;
            using(var f=look.Type(Face.Value,15,done))using(var b=new Bitmap(1,1))using(var g=Graphics.FromImage(b))markWide=(int)Math.Ceiling(LauncherLook.Wide(g,done,f))+30;
            Write(new Label(),Face.Title,17,look.Ink,source.Title,new Rectangle(Pad,10,Inside-markWide-8,28));
            mark.Look=look;mark.Ticked=true;mark.Text=done;mark.Face=Face.Value;mark.Px=15;mark.Tone=look.Ink;mark.BackColor=look.Zone;mark.Units=24;mark.Bounds=new Rectangle(Pad+Inside-markWide,12,markWide,24);Controls.Add(mark);
            aboutHigh=look.High(Face.Text,13,about,Inside);Write(new Label(),Face.Text,13,look.Soft,about,new Rectangle(Pad,37,Inside,aboutHigh));
            Write(message,Face.Text,13,look.Accent,"",new Rectangle(Pad,0,Inside,20));
            Write(name,Face.Text,13,look.Faint,"",new Rectangle(Pad,0,Inside,22));
            Write(percent,Face.Value,13,look.Ink,"",new Rectangle(Pad+Inside-60,0,60,22));percent.TextAlign=ContentAlignment.TopRight;
            progress.BackColor=look.Zone;progress.Track=look.Track;progress.Bar=look.Accent;progress.Bounds=new Rectangle(Pad,0,Inside,8);Controls.Add(progress);
            int left=Pad;
            browse=source.Browse.Select(b=>{
                var button=Button(new ArcadeButton(),b.Text,left,true);left+=button.Width+8;button.Click+=(s,e)=>Ask(b);return button;
            }).ToArray();
            Button(again,ExtraTexts.Say("Add again"),0,true);Button(change,ExtraTexts.Say("Change"),0,false);Button(remove,ExtraTexts.Say("Remove"),0,false);
            remove.Left=Pad+Inside-remove.Width;change.Left=remove.Left-8-change.Width;again.Left=change.Left-8-again.Width;
            again.Click+=(s,e)=>{if(!form.Busy&&copy!=null)Choose(copy);};
            // (Two kinds of copy: a small menu asks which.)
            change.Click+=(s,e)=>{
                if(form.Busy)return;if(source.Browse.Length==1){Ask(source.Browse[0]);return;}
                Kinds().Show(change,new Point(0,change.Height));menu.Items[0].Select();
            };
            remove.Click+=async(s,e)=>{
                if(form.Busy||!form.Confirm(ExtraTexts.Say("Remove the {0} courses and songs from this game? Your own copy isn't touched.",source.Name)))return;
                await form.Run(this,(report,token)=>source.Remove(),ExtraTexts.Say("Removing courses"),false);
            };
        }
        protected override void Dispose(bool disposing){if(disposing){tip.Dispose();if(menu!=null)menu.Dispose();}base.Dispose(disposing);}
        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;g.Clear(look.Card);LauncherLook.Smooth(g);float k=Width/(float)ExtraCoursesForm.Wide;
            using(var p=LauncherLook.Round(k/2,k/2,Width-k,Height-k,12*k))using(var b=new SolidBrush(look.Zone))using(var pen=new Pen(look.Line,k)){g.FillPath(b,p);g.DrawPath(pen,p);}
        }
        internal Control First{get{return present?redo?again:change:browse[0];}}
        void Write(Label label,Face face,float px,Color color,string text,Rectangle bounds){label.UseMnemonic=false;label.Text=text;label.Font=look.Points(face,px,text);label.ForeColor=color;label.BackColor=look.Zone;label.Bounds=new Rectangle(bounds.X-Lead,bounds.Y,bounds.Width+2*Lead,bounds.Height);Controls.Add(label);}
        ArcadeButton Button(ArcadeButton b,string text,int left,bool main){Style(look,b,text,new Rectangle(left,0,Fit(look,text),Row),main);b.BackColor=look.Zone;b.AccessibleName=text+", "+source.Title;Controls.Add(b);return b;}
        internal static int Fit(LauncherLook look,string text){using(var f=look.Type(Face.Title,15,text))return Math.Max(88,TextRenderer.MeasureText(text,f).Width+26);}
        // `main`: a filled button; the others have an outline.
        internal static void Style(LauncherLook look,ArcadeButton b,string text,Rectangle bounds,bool main){b.Look=look;b.Units=bounds.Height;b.Px=15;b.Outline=!main;b.BackColor=look.Card;b.Text=text;b.Bounds=bounds;b.Font=look.Points(main?Face.Title:Face.Value,b.Px);}
        // (Lead: a Label's text starts that far from its edge.)
        // A name that is too long loses its middle; its end stays: its region and .iso.
        internal static string Shorten(string name,Func<string,bool> fits) {
            if(fits(name))return name;
            for(int gone=2;gone<name.Length;gone++) {
                int start=(name.Length-gone+1)*2/3;string text=name.Substring(0,start).TrimEnd()+"\u2026"+name.Substring(start+gone).TrimStart();
                if(fits(text))return text;
            }
            return name;
        }
        internal ContextMenuStrip Kinds() {
            if(menu!=null)menu.Dispose();menu=new ContextMenuStrip{Renderer=new LookMenuRenderer(look),BackColor=look.Zone,ForeColor=look.Ink,Font=new Font("Segoe UI",10.5f),ShowImageMargin=false};
            foreach(var b in source.Browse){var one=b;var item=new ToolStripMenuItem(one.Text);item.Click+=(s,e)=>Ask(one);menu.Items.Add(item);}
            return menu;
        }
        void Ask(Browse kind){if(form.Busy)return;string picked=kind.Pick(form,copy);if(picked!=null)Choose(picked);}
        // A copy was picked: checked, and added straight away when it can be used.
        internal async void Choose(string path) {
            string problem=source.Check(path);if(problem!=null){Tell(problem,true);return;}
            await form.Run(this,(report,token)=>source.Import(path,report,token),ExtraTexts.Say("Adding courses"),true);
        }
        // What is there now: when the window opens, and after each job.
        internal void ShowSaved() {
            working=false;added=source.Installed()>0;present=source.Present();
            string saved=source.Saved(),text=null;copy=saved!=null&&(File.Exists(saved)||Directory.Exists(saved))?saved:null;
            if(present&&!added)text=ExtraTexts.Say("Some course files are missing or have changed. Add them again, or remove them.");
            else if(added)text=copy==null?ExtraTexts.Say("Your copy isn't where it was, so its songs don't play. Use Change to choose it again."):source.Missing();
            redo=copy!=null&&(present&&!added||text==ExtraTexts.Say(PortableGame.AddAgain));
            Tell(text,false);
        }
        // A line of its own, only when there is something to say. null: none.
        internal void Tell(string text,bool error) {
            working=false;message.Text=text??"";message.Font=look.Points(Face.Text,13,message.Text);message.ForeColor=error?look.Accent:look.Ink;Arrange();
        }
        internal void Work(string title){working=true;message.Text="";task=title;At(-1);Arrange();}
        internal void At(int value){progress.Indeterminate=value<0;if(value>=0)progress.Value=value;percent.Text=value<0?"":value+"%";}
        internal void Cancelling(){if(working)name.Text=ExtraTexts.Say("Cancelling");}
        void Arrange() {
            float k=Width/(float)ExtraCoursesForm.Wide;Func<float,int> at=v=>(int)Math.Round(v*k);int y=37+aboutHigh;
            bool says=message.Text.Length>0;message.Visible=says;  // (Visible reads false until the window is there)
            if(says){int high=look.High(Face.Text,13,message.Text,Inside);message.Top=at(y+4);message.Height=at(high);y+=high+4;}
            y+=8;bool shown=present&&!working;
            mark.Visible=added&&!working;foreach(var b in browse)b.Visible=!present&&!working;
            change.Visible=remove.Visible=shown;again.Visible=shown&&redo;progress.Visible=percent.Visible=working;name.Visible=present||working;
            foreach(var b in browse.Concat(new[]{again,change,remove}))b.Top=at(y);
            if(working){name.Text=task;name.ForeColor=look.Ink;name.Font=look.Points(Face.Text,13,name.Text);name.Width=at(Inside-60);name.Top=percent.Top=at(y);progress.Top=at(y+23);tip.SetToolTip(name,"");}
            else {
                string file=copy==null?"":Path.GetFileName(copy);if(file.Length==0)file=copy??"";
                name.ForeColor=look.Faint;name.Font=look.Points(Face.Text,13,file);name.Top=at(y+7);name.Width=(redo?again:change).Left-at(Pad+6);
                name.Text=Shorten(file,t=>TextRenderer.MeasureText(t,name.Font).Width<=name.Width-at(10));name.AccessibleDescription=copy;tip.SetToolTip(name,copy??"");
            }
            Units=y+Row+13;Height=at(Units);form.Arrange();Invalidate();
        }
        internal void Gate(){foreach(var b in browse.Concat(new[]{again,change,remove}))b.Enabled=!form.Busy;}
    }
}
