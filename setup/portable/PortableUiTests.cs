using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
namespace Outrun.Setup {
 internal static class PortableUiTests {
  static void Check(bool ok,string message){if(!ok){Console.Error.WriteLine("FAIL: "+message);throw new Exception(message);}}
  static System.Collections.Generic.IEnumerable<Control> All(Control root){foreach(Control child in root.Controls){yield return child;foreach(var nested in All(child))yield return nested;}}
  static Task Call(ImportForm form,string name,params object[] args){return (Task)typeof(ImportForm).GetMethod(name,BindingFlags.Instance|BindingFlags.NonPublic).Invoke(form,args);}
  static void Finish(Task task){var until=DateTime.UtcNow.AddSeconds(30);while(!task.IsCompleted&&DateTime.UtcNow<until){Application.DoEvents();Thread.Sleep(10);}Check(task.IsCompleted,"UI operation timed out");task.GetAwaiter().GetResult();Application.DoEvents();}
  // (Labels may lie under the version number only.)
  static void NoOverlap(ImportForm form) {
   var shown=form.Controls.Cast<Control>().Where(c=>c.Visible&&!(c is LookLabel&&c.Text.Contains("0.9"))).ToArray();
   foreach(var a in shown)foreach(var b in shown)if(a!=b&&!(a is LookLabel&&b is LookLabel))Check(!a.Bounds.IntersectsWith(b.Bounds),"Overlap: "+a.Text+" / "+b.Text);
  }
  // The two optional rows in every language: nothing shortened, the second line not too small, and the heading whole.
  static void ExtraRows(ImportForm form,bool night) {
   var look=LauncherLook.Current;var rows=form.Controls.OfType<RowButton>().Where(r=>r.Note.Length>0).ToArray();Check(rows.Length==2&&rows[0].Text=="Coast 2 Coast"&&rows[1].Text=="OutRun 2","The two optional rows");
   for(int i=0;i<5;i++) {
    typeof(ImportForm).GetMethod("SetLanguageRow",BindingFlags.Instance|BindingFlags.NonPublic).Invoke(form,new object[]{i});
    var head=form.Controls.OfType<LookLabel>().Single(l=>l.Visible&&l.Text.EndsWith(")")&&l.Text.Contains("("));
    using(var g=form.CreateGraphics()) {
     float wide=rows[0].Width*LauncherLook.Width/(float)form.ClientSize.Width;
     Func<Face,float,string,float> needs=(face,px,text)=>{using(var f=look.Type(face,px,text))return LauncherLook.Wide(g,text,f);};
     Check(needs(Face.Title,head.Px,head.Text)*14/head.Px<=wide,"Heading too long: "+head.Text);
     foreach(var r in rows) {
      Check(needs(Face.Text,17,r.Text)+14+needs(Face.Value,17,r.Value)<=wide-21,"Row too long ("+(night?"night":"day")+"): "+r.Text+" / "+r.Value);
      Check(needs(Face.Text,11.5f,r.Note)<=wide-25,"Second line too long ("+(night?"night":"day")+"): "+r.Note);
     }
    }
   }
   typeof(ImportForm).GetMethod("SetLanguageRow",BindingFlags.Instance|BindingFlags.NonPublic).Invoke(form,new object[]{0});
  }
  [STAThread]static int Main(string[] args){try{
   Application.EnableVisualStyles();var fresh=new PortableGame(args[0]);
   Check(new ImportManifest().runtimePatchVersion==PortableGame.Version(),"An import doesn't note this launcher's version");
   using(var form=new ImportForm(fresh,null,true)){
    form.RefreshReady();Check(!form.PlayEnabled&&form.BrowseEnabled&&!form.ExtraEnabled,"Fresh gating");
    Check(All(form).OfType<CheckBox>().Count()==3&&All(form).OfType<CheckBox>().All(c=>!c.Checked),"Unchecked Extras");
    Check(!All(form).OfType<Label>().Any(c=>c.Text.Contains("No compatible")),"Redundant status");
    Check(Math.Abs(form.ClientSize.Width*LauncherLook.Height-form.ClientSize.Height*LauncherLook.Width)<=2*LauncherLook.Width&&form.ClientSize.Width>=LauncherLook.Width,"Window size");
    Check(All(form).All(c=>c.AllowDrop),"Drop targets missing on nested controls");
    form.ShowInTaskbar=false;form.Opacity=0;try{form.Show();Application.DoEvents();}catch(Exception e){Console.Error.WriteLine("Opening test form: "+e);throw;}
    SynchronizationContext.SetSynchronizationContext(new WindowsFormsSynchronizationContext());
    Directory.CreateDirectory(args[0]);string invalid=Path.Combine(args[0],"invalid-package.txt");File.WriteAllText(invalid,"Not an Xbox package");
    Finish(Call(form,"SelectInput",invalid));
    Check(!form.PlayEnabled&&form.BrowseEnabled&&!Directory.Exists(fresh.Assets),"Invalid input accepted or gating failed");
    Check(All(form).OfType<LinkLabel>().Any(c=>c.Visible),"Error detail link missing");
    Check(File.ReadAllText(invalid)=="Not an Xbox package","Original input changed");
    var task=Call(form,"Run",(Action)(()=>{var token=((CancellationTokenSource)typeof(ImportForm).GetField("cancellation",BindingFlags.Instance|BindingFlags.NonPublic).GetValue(form)).Token;token.WaitHandle.WaitOne(5000);token.ThrowIfCancellationRequested();}),"Checking cancellation");
    Check(!form.PlayEnabled&&!form.BrowseEnabled,"Busy gating failed");
    Check(All(form).OfType<CheckBox>().All(c=>!c.Enabled),"Busy Extras still enabled");
    All(form).OfType<Button>().Single(b=>b.Text=="Cancel").PerformClick();Finish(task);
    Check(form.BrowseEnabled&&!form.PlayEnabled,"Cancel did not restore gating");
    Check(All(form).OfType<Label>().Any(c=>c.Text=="Import cancelled"),"Cancellation status missing");
    Check(!All(form).OfType<Label>().Any(c=>c.Text.Contains("untouched")),"The card says twice that the package isn't changed");
    Check(!All(form).OfType<LinkLabel>().Any(c=>c.Visible),"Stale error after cancellation");
    // Coast 2 Coast or OutRun 2 before the game itself: told what comes first.
    var disc=new byte[0x11000];foreach(int at in new[]{0x10000,0x10800-20})System.Text.Encoding.ASCII.GetBytes("MICROSOFT*XBOX*MEDIA").CopyTo(disc,at);
    string other=Path.Combine(args[0],"other.iso"),folder=Path.Combine(args[0],"other");File.WriteAllBytes(other,disc);Directory.CreateDirectory(Path.Combine(folder,"Scripts","bin"));Directory.CreateDirectory(Path.Combine(folder,"Stage","PALM"));
    foreach(string path in new[]{other,folder}) {
     Finish(Call(form,"SelectInput",path));Check(All(form).OfType<Label>().Any(c=>c.Visible&&c.Text=="Add OutRun Online Arcade first")&&form.BrowseEnabled&&!form.PlayEnabled,"The other games before the game: "+path);
    }
    form.Close();
   }
   // The clock's choice, and the pictures and fonts inside the program.
   Check(LauncherLook.IsNight(new DateTime(2026,12,31,19,0,0))&&LauncherLook.IsNight(new DateTime(2026,12,31,5,59,0))&&!LauncherLook.IsNight(new DateTime(2026,12,31,6,0,0))&&!LauncherLook.IsNight(new DateTime(2026,12,31,18,59,0)),"Day and night hours");
   foreach(string name in new[]{"day.jpg","night.jpg","night-logo.png","day-400.ttf","day-500.ttf","day-600.ttf","day-800.ttf","night-500.ttf","night-600.ttf","night-900.ttf"})Check(typeof(ImportForm).Assembly.GetManifestResourceInfo("launcher."+name)!=null,"Missing in the program: "+name);
   // Each look finds its four faces by name, so plain Latin text is never drawn in Segoe UI (the night fonts once carried a
   // STAT table, and Windows named them "... Night 500 Mediu" instead).
   foreach(bool night in new[]{false,true}){LauncherLook.Forced=night;var look=LauncherLook.Current;
    foreach(Face face in Enum.GetValues(typeof(Face))){
     Check(look.FaceName(face)!=null,(night?"Night":"Day")+" font not found: "+face);
     using(var font=look.Type(face,16,"Play Language Version 0.9.6"))Check(font.Name!="Segoe UI",(night?"Night":"Day")+" text in Segoe UI: "+face);
    }}
   LauncherLook.Forced=null;
   var imported=new PortableGame(args[1]);Check(imported.Ready(),"Existing imported fixture not ready");
   using(var form=new ImportForm(imported,null,true)){form.RefreshReady();Check(form.PlayEnabled&&!form.BrowseEnabled&&form.ExtraEnabled,"Imported gating");}
   foreach(bool night in new[]{false,true}){LauncherLook.Forced=night;
   using(var form=new ImportForm(imported,null,true)){
    form.ShowInTaskbar=false;form.Opacity=0;form.RefreshReady();form.Show();Application.DoEvents();
    Check(form.Controls.OfType<RowCheck>().All(c=>c.Visible)&&form.Controls.OfType<RowButton>().Count(c=>c.Visible)==4,"A setting is missing when ready");
    NoOverlap(form);ExtraRows(form,night);
    form.Close();
   }
   // The first screen has the two optional games too, switched off until the game itself is there.
   using(var form=new ImportForm(fresh,null,true)) {
    form.ShowInTaskbar=false;form.Opacity=0;form.Preview("empty");form.Show();Application.DoEvents();
    NoOverlap(form);ExtraRows(form,night);Check(form.Controls.OfType<RowButton>().Count(c=>c.Visible&&!c.Enabled)==2,"The optional games before the game");
    form.Close();
   }
   foreach(string state in new[]{"error","problem","progress"})using(var form=new ImportForm(fresh,null,true)){form.ShowInTaskbar=false;form.Opacity=0;form.Preview(state);form.Show();Application.DoEvents();NoOverlap(form);form.Close();}
   foreach(string state in new[]{"empty","selected","validation","progress","complete","error"})using(var form=new ImportForm(fresh,null,true)){
    form.Preview(state);Check(form.PlayEnabled==(state=="complete"),"Preview Play gating: "+state);
    Check(form.BrowseEnabled!=(state=="validation"||state=="progress"||state=="complete"),"Preview Browse gating: "+state);
   }}
   Console.WriteLine("PASS: clean/imported Play gating, unchecked Extras, nested drop targets, actual invalid-package rejection and preservation, async Cancel and busy gating, recoverable error details, six preview states; imported fixture read only");return 0;
  }catch(Exception e){Console.Error.WriteLine(e);return 1;}}
 }
}
