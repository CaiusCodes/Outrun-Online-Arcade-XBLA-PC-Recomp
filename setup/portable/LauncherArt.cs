using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace Outrun.Setup {
    // The launcher's two looks, on the same controls: Day coast, and City night after dark (this PC's clock).
    // Pictures and fonts are resources in the .exe (setup/portable/launcher, docs/LAUNCHER-LOOK.md). The pictures are our own
    // drawings, with no game graphics or manufacturer marks. Everything is laid out in 1080 x 660 units.
    internal enum Face{Text,Value,Title,Heavy}
    internal sealed class LauncherLook {
        internal const int Width=1080,Height=660;
        internal readonly bool Night;
        internal readonly Color Card,Line,Ink,Label,Soft,Faint,Accent,AccentInk,Edge,Zone,Off,OffInk,Track,Good;
        internal readonly Color PlayTop,PlayBottom,PlayLight,PlayDark,PlayInk;
        internal readonly Rectangle CardBox;
        readonly Image scene;internal readonly Image Logo;
        readonly PrivateFontCollection fonts=new PrivateFontCollection();readonly FontFamily[] faces=new FontFamily[4];
        // --day or --night (for looking at both); else by the clock.
        internal static bool? Forced;
        internal static bool IsNight(DateTime now){return now.Hour>=19||now.Hour<6;}
        static LauncherLook current;
        internal static LauncherLook Current{get{bool night=Forced??IsNight(DateTime.Now);if(current==null||current.Night!=night)current=new LauncherLook(night);return current;}}
        static Color C(int rgb){return Color.FromArgb(255,rgb>>16&255,rgb>>8&255,rgb&255);}
        LauncherLook(bool night) {
            Night=night;
            if(night) {
                Card=C(0x0A1033);Line=C(0x26316A);Ink=C(0xF1F3FF);Label=Ink;Soft=C(0xC6CFF5);Faint=C(0xB4BEEB);Accent=C(0xFFC872);AccentInk=Card;Edge=C(0x5A69B8);Zone=C(0x111A47);Off=C(0x1C2657);OffInk=C(0x98A5DC);Track=Line;Good=Accent;
                PlayTop=C(0xFFD892);PlayBottom=C(0xFFB956);PlayLight=C(0xFFF0CC);PlayDark=C(0xD98F33);PlayInk=Card;CardBox=new Rectangle(28,28,340,604);
            }else {
                Card=C(0x0A2135);Line=C(0x234059);Ink=Color.White;Label=C(0xBCD0DE);Soft=C(0xD5E3EC);Faint=C(0xA6BCCC);Accent=C(0xFFC93C);AccentInk=Card;Edge=C(0x4F7D9C);Zone=C(0x0F2C44);Off=C(0x17354D);OffInk=C(0x8FAABD);Track=C(0x1E3F59);Good=C(0x3CC47C);
                PlayTop=C(0xEE3A34);PlayBottom=C(0xCC1D26);PlayLight=C(0xFF8A78);PlayDark=C(0x96121C);PlayInk=Color.White;CardBox=new Rectangle(716,28,336,604);
            }
            scene=Picture(night?"night.jpg":"day.jpg");if(night)Logo=Picture("night-logo.png");
            string[] files=night?new[]{"night-500.ttf","night-600.ttf","night-600.ttf","night-900.ttf"}:new[]{"day-400.ttf","day-500.ttf","day-600.ttf","day-800.ttf"};
            string[] names=night?new[]{"Night 500","Night 600","Night 600","Night 900"}:new[]{"Day 400","Day 500","Day 600","Day 800"};
            foreach(string file in files.Distinct())AddFont(file);
            for(int i=0;i<4;i++)faces[i]=fonts.Families.FirstOrDefault(f=>f.Name=="OutRun Launcher "+names[i]);
        }
        static byte[] Resource(string name){using(var s=typeof(LauncherLook).Assembly.GetManifestResourceStream("launcher."+name)){if(s==null)return null;using(var m=new MemoryStream()){s.CopyTo(m);return m.ToArray();}}}
        static Image Picture(string name){byte[] b=Resource(name);return b==null?null:Image.FromStream(new MemoryStream(b));}  // (the stream stays open, as GDI+ asks)
        void AddFont(string name) {
            byte[] b=Resource(name);if(b==null)return;
            IntPtr p=Marshal.AllocCoTaskMem(b.Length);Marshal.Copy(b,0,p,b.Length);  // (kept: the collection reads it for as long as it lives)
            try{fonts.AddMemoryFont(p,b.Length);}catch(Exception){}                   // Segoe UI then
            uint count;try{AddFontMemResourceEx(p,(uint)b.Length,IntPtr.Zero,out count);}catch(Exception){}  // for Windows' own text boxes and labels
        }
        [DllImport("gdi32.dll")]static extern IntPtr AddFontMemResourceEx(IntPtr font,uint size,IntPtr reserved,out uint count);
        // The family Windows found for each face, or null (then Segoe UI). For PortableUiTests.
        internal string FaceName(Face face){var family=faces[(int)face];return family==null?null:family.Name;}
        // The launcher fonts have Latin letters only: a path or a message with others is drawn in Segoe UI, which Windows completes.
        internal Font Type(Face face,float px,string text) {
            var family=faces[(int)face];
            if(family==null||text.Any(c=>c>=0x180&&!(c>=0x2010&&c<=0x2026)))return new Font("Segoe UI",px*.95f,face==Face.Text?FontStyle.Regular:face==Face.Heavy?FontStyle.Bold|FontStyle.Italic:FontStyle.Bold,GraphicsUnit.Pixel);
            return new Font(family,px,FontStyle.Regular,GraphicsUnit.Pixel);
        }
        // The same for Windows' own controls (the Extra courses and update windows), which Windows scales with the text size.
        internal Font Points(Face face,float px,string text=""){using(var f=Type(face,px,text))return new Font(f.FontFamily,f.Size*.75f,f.Style,GraphicsUnit.Point);}
        // The height a text needs in a label of this width, before that scaling (labels break lines some pixels early).
        internal int High(Face face,float px,string text,int width){using(var f=Type(face,px,text))return TextRenderer.MeasureText(text,f,new Size(width-8,10000),TextFormatFlags.WordBreak).Height+2;}  // (-8: as ExtraCoursesTests checks)
        internal static StringFormat Format(StringAlignment align,StringAlignment line,bool wrap) {
            var f=new StringFormat(StringFormat.GenericTypographic){Alignment=align,LineAlignment=line,Trimming=StringTrimming.EllipsisCharacter};
            f.FormatFlags=wrap?StringFormatFlags.LineLimit:StringFormatFlags.NoWrap;return f;
        }
        internal static float Wide(Graphics g,string text,Font font){using(var f=Format(StringAlignment.Near,StringAlignment.Near,false))return g.MeasureString(text,font,100000,f).Width;}
        internal void Write(Graphics g,string text,Face face,float px,Color color,RectangleF box,StringAlignment align=StringAlignment.Near,StringAlignment line=StringAlignment.Center,bool wrap=false) {
            if(string.IsNullOrEmpty(text))return;
            using(var font=Type(face,px,text))using(var f=Format(align,line,wrap))using(var b=new SolidBrush(color))g.DrawString(text,font,b,box,f);
        }
        internal static void Smooth(Graphics g){g.SmoothingMode=SmoothingMode.AntiAlias;g.TextRenderingHint=TextRenderingHint.AntiAlias;g.PixelOffsetMode=PixelOffsetMode.Half;}
        internal static GraphicsPath Round(float x,float y,float w,float h,float r) {
            var p=new GraphicsPath();float d=Math.Max(.1f,Math.Min(2*r,Math.Min(w,h)));
            p.AddArc(x,y,d,d,180,90);p.AddArc(x+w-d,y,d,d,270,90);p.AddArc(x+w-d,y+h-d,d,d,0,90);p.AddArc(x,y+h-d,d,d,90,90);p.CloseFigure();return p;
        }
        internal static void Fill(Graphics g,Color c,float x,float y,float w,float h,float r){using(var p=Round(x,y,w,h,r))using(var b=new SolidBrush(c))g.FillPath(b,p);}
        internal static void Tick(Graphics g,Color back,Color mark,float x,float y,float d) {
            using(var b=new SolidBrush(back))g.FillEllipse(b,x,y,d,d);
            using(var p=new Pen(mark,d/9){StartCap=LineCap.Round,EndCap=LineCap.Round,LineJoin=LineJoin.Round})g.DrawLines(p,new[]{new PointF(x+d*.278f,y+d*.517f),new PointF(x+d*.433f,y+d*.672f),new PointF(x+d*.733f,y+d*.356f)});
        }
        internal static void Focus(Graphics g,Color c,float x,float y,float w,float h,float r){using(var p=Round(x,y,w,h,r))using(var pen=new Pen(c,2))g.DrawPath(pen,p);}
        // The whole window behind the controls, at its real size.
        internal Bitmap Paint(Size size) {
            var bitmap=new Bitmap(size.Width,size.Height,System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
            using(var g=Graphics.FromImage(bitmap)) {
                g.Clear(Card);g.InterpolationMode=InterpolationMode.HighQualityBicubic;g.PixelOffsetMode=PixelOffsetMode.HighQuality;
                if(scene!=null)using(var edge=new System.Drawing.Imaging.ImageAttributes()){edge.SetWrapMode(WrapMode.TileFlipXY);g.DrawImage(scene,new Rectangle(Point.Empty,size),0,0,scene.Width,scene.Height,GraphicsUnit.Pixel,edge);}
                g.SmoothingMode=SmoothingMode.AntiAlias;g.ScaleTransform(size.Width/(float)Width,size.Height/(float)Height);
                for(int i=26;i>=1;i--)Fill(g,Color.FromArgb(i>17?1:i>8?(Night?4:2):Night?7:5,0,12,26),CardBox.X-i,CardBox.Y+10-i,CardBox.Width+2*i,CardBox.Height+2*i,20+i);
                if(Night)Fill(g,C(0x2C3873),CardBox.X-1,CardBox.Y-1,CardBox.Width+2,CardBox.Height+2,21);
                Fill(g,Card,CardBox.X,CardBox.Y,CardBox.Width,CardBox.Height,20);
                if(Logo!=null)g.DrawImage(Logo,new RectangleF(CardBox.X+28,CardBox.Y+28,Logo.Width/3f,Logo.Height/3f));
            }
            return bitmap;
        }
        // The top of the picture, for the update window.
        internal void PaintBanner(Graphics g,Size size) {
            g.InterpolationMode=InterpolationMode.HighQualityBicubic;g.PixelOffsetMode=PixelOffsetMode.HighQuality;g.Clear(Card);if(scene==null)return;
            float wide=scene.Width*.86f,high=wide*size.Height/size.Width;g.DrawImage(scene,new Rectangle(Point.Empty,size),0,0,wide,high,GraphicsUnit.Pixel);
            if(Logo==null)return;
            var left=new Rectangle(0,0,size.Width/2,size.Height);using(var b=new LinearGradientBrush(left,Color.FromArgb(215,Card),Color.FromArgb(0,Card),0f))g.FillRectangle(b,0,0,size.Width/2-1,size.Height);
            g.DrawImage(Logo,new RectangleF(size.Width*.035f,size.Height*.16f,Logo.Width*size.Height/560f,Logo.Height*size.Height/560f));
        }
    }
    internal sealed class CoastScene:Control {
        internal CoastScene(){DoubleBuffered=true;AccessibleRole=AccessibleRole.Graphic;AccessibleName="OutRun Online Arcade: a red open sports car on a coast road";}
        protected override void OnPaint(PaintEventArgs e){LauncherLook.Current.PaintBanner(e.Graphics,ClientSize);}
    }
    // Text on the launcher's card.
    internal sealed class LookLabel:Label {
        internal LauncherLook Look;internal Face Face;internal float Px;internal Color Tone;internal bool Wrap,Shrink,Ticked;internal int Units;internal StringAlignment Across=StringAlignment.Near;
        internal float Drawn;  // the text's width in units, as last drawn
        internal LookLabel(){DoubleBuffered=true;AutoSize=false;UseMnemonic=false;}
        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;g.Clear(BackColor);LauncherLook.Smooth(g);float s=Height/(float)Units;g.ScaleTransform(s,s);float w=Width/s,px=Px,x=0;
            if(Ticked){LauncherLook.Tick(g,Look.Good,Look.Card,0,(Wrap?22:Units)/2f-9,18);x=27;}
            using(var font=Look.Type(Face,px,Text))Drawn=LauncherLook.Wide(g,Text,font);
            if(Shrink&&Drawn>w-x)px=Math.Max(14,px*(w-x)/Drawn*.96f);
            Look.Write(g,Text,Face,px,Tone,new RectangleF(x,0,w-x,Units),Across,Wrap?StringAlignment.Near:StringAlignment.Center,Wrap);
        }
    }
    internal sealed class LookLink:LinkLabel {
        internal LauncherLook Look;internal int Units;
        internal LookLink(){DoubleBuffered=true;AutoSize=false;}
        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;g.Clear(BackColor);LauncherLook.Smooth(g);float s=Height/(float)Units;g.ScaleTransform(s,s);float w=Width/s;
            using(var font=Look.Type(Face.Value,14,Text)) {
                float wide=LauncherLook.Wide(g,Text,font),x=(w-wide)/2;Look.Write(g,Text,Face.Value,14,Look.Accent,new RectangleF(x-2,0,wide+6,Units-2));
                using(var p=new Pen(Look.Accent,Focused&&ShowFocusCues?2:1))g.DrawLine(p,x,Units-2,x+wide,Units-2);
            }
        }
    }
    // One setting: its name, and its value or (at night, for on and off) a switch.
    internal static class SettingRow {
        // `note`: a second, smaller line under the name.
        internal static void Paint(Graphics g,Control c,LauncherLook look,int units,string value,bool toggle,bool on,bool hover,bool focus,string note="") {
            g.Clear(c.BackColor);LauncherLook.Smooth(g);float s=c.Height/(float)units;g.ScaleTransform(s,s);float w=c.Width/s,mid=(units-1)/2f;bool live=c.Enabled;
            using(var p=new Pen(look.Line,1))g.DrawLine(p,0,units-.5f,w,units-.5f);
            float right=w;Color name=!live?look.OffInk:hover?Color.White:look.Label,shown=!live?look.OffInk:look.Night?look.Accent:look.Ink;
            if(toggle) {
                float high=Math.Min(28,units-8),wide=high*12/7,dot=high-6;  // (the switch: smaller in a low row)
                LauncherLook.Fill(g,!live?look.Off:on?look.Accent:Color.FromArgb(70,83,154),w-wide,mid-high/2,wide,high,high/2);
                using(var b=new SolidBrush(!live?look.OffInk:on?look.Card:Color.FromArgb(214,221,255)))g.FillEllipse(b,on?w-dot-3:w-wide+3,mid-dot/2,dot,dot);right=w-wide-10;
            }else {
                using(var p=new Pen(live?look.Accent:look.OffInk,2.2f){StartCap=LineCap.Round,EndCap=LineCap.Round,LineJoin=LineJoin.Round})g.DrawLines(p,new[]{new PointF(w-7.5f+(hover&&live?1:0),mid-5.5f),new PointF(w-2+(hover&&live?1:0),mid),new PointF(w-7.5f+(hover&&live?1:0),mid+5.5f)});
                right=w-21;
            }
            float top=0,line=units-1;
            if(note.Length>0) {  // (both lines together in the middle of the row)
                top=(units-1-36)/2f;line=21;float px=13,room=right-4,needs;using(var font=look.Type(Face.Text,px,note))needs=LauncherLook.Wide(g,note,font);
                look.Write(g,note,Face.Text,needs>room?Math.Max(10.5f,px*room/needs*.98f):px,!live?look.OffInk:look.Soft,new RectangleF(0,top+19,room+2,17));
            }
            float nameWide;using(var font=look.Type(Face.Text,17,c.Text))nameWide=LauncherLook.Wide(g,c.Text,font);
            // The value keeps its room (up to half the row): a long name ("Parcours supplémentaires") is shortened, not "Added".
            float valueWide=46;if(!toggle)using(var font=look.Type(Face.Value,17,value))valueWide=Math.Max(46,LauncherLook.Wide(g,value,font)+4);
            nameWide=Math.Min(nameWide,right-14-Math.Min(valueWide,(right-14)/2));look.Write(g,c.Text,Face.Text,17,name,new RectangleF(0,top,nameWide+4,line));
            if(!toggle)look.Write(g,value,Face.Value,17,shown,new RectangleF(nameWide+14,top,right-nameWide-14,line),StringAlignment.Far);
            if(focus)LauncherLook.Focus(g,look.Accent,1,3,w-2,units-7,6);
        }
    }
    internal sealed class RowButton:Button {
        internal LauncherLook Look;internal int Units;string value="",note="";bool hover;
        internal string Value{get{return value;}set{this.value=value;Described();}}
        internal string Note{get{return note;}set{note=value;Described();}}  // a second line
        void Described(){AccessibleDescription=note.Length>0?value+". "+note:value;Invalidate();}
        internal RowButton(){FlatStyle=FlatStyle.Flat;FlatAppearance.BorderSize=0;DoubleBuffered=true;Cursor=Cursors.Hand;UseMnemonic=false;}
        protected override void OnMouseEnter(EventArgs e){hover=true;Invalidate();base.OnMouseEnter(e);}
        protected override void OnMouseLeave(EventArgs e){hover=false;Invalidate();base.OnMouseLeave(e);}
        protected override void OnPaint(PaintEventArgs e){SettingRow.Paint(e.Graphics,this,Look,Units,value,false,false,hover,Focused&&ShowFocusCues,note);}
    }
    internal sealed class RowCheck:CheckBox {
        internal LauncherLook Look;internal int Units;internal string On="On",Off="Off";bool hover;
        internal RowCheck(){DoubleBuffered=true;AutoSize=false;Cursor=Cursors.Hand;UseMnemonic=false;}
        protected override void OnMouseEnter(EventArgs e){hover=true;Invalidate();base.OnMouseEnter(e);}
        protected override void OnMouseLeave(EventArgs e){hover=false;Invalidate();base.OnMouseLeave(e);}
        protected override void OnCheckedChanged(EventArgs e){Invalidate();base.OnCheckedChanged(e);}
        protected override void OnPaint(PaintEventArgs e){SettingRow.Paint(e.Graphics,this,Look,Units,Checked?On:Off,Look.Night,Checked,hover,Focused&&ShowFocusCues);}
    }
    // The dark menus of Language and Save folder.
    internal sealed class LookMenuColors:ProfessionalColorTable {
        readonly LauncherLook look;internal LookMenuColors(LauncherLook look){this.look=look;UseSystemColors=false;}
        public override Color ToolStripDropDownBackground{get{return look.Zone;}}
        public override Color ImageMarginGradientBegin{get{return look.Zone;}}
        public override Color ImageMarginGradientMiddle{get{return look.Zone;}}
        public override Color ImageMarginGradientEnd{get{return look.Zone;}}
        public override Color MenuBorder{get{return look.Edge;}}
        public override Color MenuItemBorder{get{return look.Edge;}}
        public override Color MenuItemSelected{get{return look.Off;}}
        public override Color SeparatorDark{get{return look.Line;}}
        public override Color SeparatorLight{get{return look.Line;}}
        public override Color CheckBackground{get{return look.Edge;}}
        public override Color CheckSelectedBackground{get{return look.Edge;}}
        public override Color CheckPressedBackground{get{return look.Edge;}}
    }
    internal sealed class LookMenuRenderer:ToolStripProfessionalRenderer {
        readonly LauncherLook look;internal LookMenuRenderer(LauncherLook look):base(new LookMenuColors(look)){this.look=look;RoundedEdges=false;}
        protected override void OnRenderItemText(ToolStripItemTextRenderEventArgs e){e.TextColor=e.Item.Enabled?look.Ink:look.OffInk;base.OnRenderItemText(e);}
    }
    internal sealed class ArcadeButton:Button {
        internal bool Primary,Outline;internal LauncherLook Look;internal int Units;
        internal float Px;  // the text's size in units; 0: 52 for Play, else 17
        bool hover,pressed;
        internal ArcadeButton(){FlatStyle=FlatStyle.Flat;FlatAppearance.BorderSize=0;DoubleBuffered=true;Cursor=Cursors.Hand;UseVisualStyleBackColor=false;}
        protected override void OnMouseEnter(EventArgs e){hover=true;Invalidate();base.OnMouseEnter(e);}
        protected override void OnMouseLeave(EventArgs e){hover=pressed=false;Invalidate();base.OnMouseLeave(e);}
        protected override void OnMouseDown(MouseEventArgs e){pressed=true;Invalidate();base.OnMouseDown(e);}
        protected override void OnMouseUp(MouseEventArgs e){pressed=false;Invalidate();base.OnMouseUp(e);}
        protected override void OnEnabledChanged(EventArgs e){Cursor=Enabled?Cursors.Hand:Cursors.Default;Invalidate();base.OnEnabledChanged(e);}
        static Color Lit(Color c,float by){return Color.FromArgb(c.R+(int)((255-c.R)*by),c.G+(int)((255-c.G)*by),c.B+(int)((255-c.B)*by));}
        static Color Dim(Color c,float by){return Color.FromArgb((int)(c.R*(1-by)),(int)(c.G*(1-by)),(int)(c.B*(1-by)));}
        Color State(Color c){return pressed?Dim(c,.14f):hover?Lit(c,.12f):c;}
        protected override void OnPaint(PaintEventArgs e){
            var g=e.Graphics;g.Clear(BackColor);LauncherLook.Smooth(g);float px=Px>0?Px:Primary?52:17;
            float s=Height/(float)Units;g.ScaleTransform(s,s);float w=Width/s,h=Units;
            if(Primary) {
                if(!Enabled)LauncherLook.Fill(g,Look.Off,0,0,w,h,12);
                else using(var p=LauncherLook.Round(0,0,w,h,12)) {
                    var clip=g.Save();LauncherLook.Fill(g,Look.PlayDark,0,0,w,h,12);LauncherLook.Fill(g,Look.PlayLight,0,0,w,h-4,12);
                    using(var face=LauncherLook.Round(0,2,w,h-6,12))using(var b=new LinearGradientBrush(new RectangleF(0,0,w,h),State(Look.PlayTop),State(Look.PlayBottom),90f))g.FillPath(b,face);
                    g.Restore(clip);
                }
                using(var path=new GraphicsPath(FillMode.Winding))using(var font=Look.Type(Face.Heavy,px,Text))using(var f=LauncherLook.Format(StringAlignment.Near,StringAlignment.Near,false)) {
                    path.AddString(Text,font.FontFamily,(int)font.Style,px,PointF.Empty,f);var box=path.GetBounds();
                    // Centred on the capital height: a "y" hangs below it.
                    float cap;using(var one=new GraphicsPath()){one.AddString("P",font.FontFamily,(int)font.Style,px,PointF.Empty,f);var b=one.GetBounds();cap=b.Y+b.Height/2;}
                    using(var m=new Matrix()){m.Translate(w/2-box.X-box.Width/2,h/2-cap+(Look.Night?-px/26:0));path.Transform(m);}
                    using(var b=new SolidBrush(Enabled?Look.PlayInk:Look.OffInk))g.FillPath(b,path);
                }
            }else if(Outline) {
                using(var p=LauncherLook.Round(1,1,w-2,h-2,9)){if(hover&&Enabled)using(var b=new SolidBrush(Look.Off))g.FillPath(b,p);using(var pen=new Pen(Enabled?Look.Edge:Look.Line,2))g.DrawPath(pen,p);}
                Look.Write(g,Text,Face.Value,px,Enabled?Look.Ink:Look.OffInk,new RectangleF(0,0,w,h),StringAlignment.Center);
            }else {
                LauncherLook.Fill(g,Enabled?State(Look.Accent):Look.Off,0,0,w,h,9);
                Look.Write(g,Text,Face.Title,px,Enabled?Look.AccentInk:Look.OffInk,new RectangleF(0,0,w,h),StringAlignment.Center);
            }
            if(Focused&&ShowFocusCues)LauncherLook.Focus(g,Primary||!Outline?Look.AccentInk:Look.Accent,4,4,w-8,h-8,Primary?8:6);
        }
    }
    // Where a package is dropped.
    internal sealed class PackagePanel:Panel {
        internal LauncherLook Look;internal int Units;internal string Prompt="";internal bool DragActive,Failed;
        internal PackagePanel(){DoubleBuffered=true;}
        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;g.Clear(BackColor);LauncherLook.Smooth(g);float s=Height/(float)Units;g.ScaleTransform(s,s);float w=Width/s,h=Units;
            using(var p=LauncherLook.Round(1,1,w-2,h-2,14)) {
                using(var b=new SolidBrush(DragActive?Look.Off:Look.Zone))g.FillPath(b,p);
                using(var pen=new Pen(DragActive||Failed?Look.Accent:Look.Edge,2)){if(!DragActive)pen.DashPattern=new[]{3f,2f};g.DrawPath(pen,p);}
            }
            float d=Look.Night?24:38,x=w/2-d/2,y=Look.Night?8:14,u=d/48;
            using(var pen=new Pen(Look.Accent,4*u){StartCap=LineCap.Round,EndCap=LineCap.Round,LineJoin=LineJoin.Round})using(var tray=new GraphicsPath()) {
                g.DrawLine(pen,x+24*u,y+6*u,x+24*u,y+29*u);g.DrawLines(pen,new[]{new PointF(x+14.5f*u,y+20*u),new PointF(x+24*u,y+29.5f*u),new PointF(x+33.5f*u,y+20*u)});
                tray.AddLine(x+7*u,y+31*u,x+7*u,y+38*u);tray.AddArc(x+7*u,y+34*u,8*u,8*u,180,-90);tray.AddLine(x+11*u,y+42*u,x+37*u,y+42*u);tray.AddArc(x+33*u,y+34*u,8*u,8*u,90,-90);tray.AddLine(x+41*u,y+38*u,x+41*u,y+31*u);g.DrawPath(pen,tray);
            }
            Look.Write(g,Prompt,Face.Value,16,Look.Ink,new RectangleF(0,y+d+(Look.Night?1:5),w,26),StringAlignment.Center);
        }
    }
    // The three steps of an import.
    internal sealed class ImportSteps:Control {
        internal LauncherLook Look;internal int Units;int step;
        internal int Step{get{return step;}set{if(step==value)return;step=value;Invalidate();}}
        internal ImportSteps(){DoubleBuffered=true;SetStyle(ControlStyles.Selectable,false);}
        static readonly string[] Done={"Package checked","Game files copied","Final check done"},Now={"Checking the package","Copying game files","Final check"};
        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;g.Clear(BackColor);LauncherLook.Smooth(g);float s=Height/(float)Units;g.ScaleTransform(s,s);float w=Width/s,row=Units/3f;
            for(int i=0;i<3;i++) {
                float mid=row*(i+.5f);
                if(i<step)LauncherLook.Tick(g,Look.Good,Look.Card,0,mid-9,18);
                else using(var p=new Pen(i==step?Look.Accent:Look.OffInk,i==step?5:2)){float o=p.Width/2;g.DrawEllipse(p,o,mid-9+o,18-2*o,18-2*o);}
                Look.Write(g,(i<step?Done:Now)[i],i==step?Face.Title:Face.Text,16,i>step?Look.OffInk:Color.White,new RectangleF(28,row*i,w-28,row));
            }
        }
    }
    internal sealed class ImportProgress:Control {
        readonly Timer timer=new Timer{Interval=40};int value,phase;bool indeterminate;
        internal Color Track=LauncherLook.Current.Track,Bar=LauncherLook.Current.Accent;
        internal int Value{get{return value;}set{this.value=Math.Max(0,Math.Min(100,value));Invalidate();}}
        internal bool Indeterminate{get{return indeterminate;}set{indeterminate=value;timer.Enabled=value&&Visible;Invalidate();}}
        internal ImportProgress(){DoubleBuffered=true;timer.Tick+=(s,e)=>{phase=(phase+2)%140;Invalidate();};}
        protected override void OnVisibleChanged(EventArgs e){timer.Enabled=indeterminate&&Visible;base.OnVisibleChanged(e);}
        protected override void Dispose(bool disposing){if(disposing)timer.Dispose();base.Dispose(disposing);}
        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;g.Clear(BackColor);LauncherLook.Smooth(g);float r=Height/2f;LauncherLook.Fill(g,Track,0,0,Width,Height,r);
            using(var all=LauncherLook.Round(0,0,Width,Height,r)) {
                g.SetClip(all);
                if(indeterminate)LauncherLook.Fill(g,Bar,Width*(phase-40)/100f,0,Width*.4f,Height,r);else if(value>0)LauncherLook.Fill(g,Bar,0,0,Math.Max(Height,Width*value/100f),Height,r);
            }
        }
    }
}
