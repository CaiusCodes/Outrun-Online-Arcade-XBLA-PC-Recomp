using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;

// The stage models of the original Xbox OutRun 2 and OutRun 2006: Coast 2 Coast for the XBLA game. A port of
// tools/scud_daytona (sumo_model.py, swizzle.py, v12_to_v10.py, c2c_xbox.py, pmt10_writer.py, check_smt13.py), checked
// byte for byte against it with tools/compare_or2_import.py; the research behind it is described there.
//
// OutRun 2's files are Sumo containers version 12: 32-bit textures in Morton order, normals packed into 32 bits, quads
// and triangle lists, and the matrices next to each object. Coast 2 Coast's have the PC edition's records (version 10)
// with the same textures and normals as OutRun 2's. ToPc turns either into the PC edition's container, which Or2Model
// already converts to the XBLA game's version 13. Or2ModelCheck then follows every pointer, count and index the game
// follows: a model that fails there would make the game read outside the file.
//
// All of it is little-endian: u32 objects, u32 textures, u32 system size, u32 video size, system part, video part;
// offsets in the system part count from its start. What isn't understood is refused. C# 5: no newer syntax.
namespace Outrun.Setup {
    [StructLayout(LayoutKind.Explicit)] internal struct FloatBits {
        [FieldOffset(0)] internal float F;[FieldOffset(0)] internal uint U;
        internal static float ToFloat(uint u){return new FloatBits{U=u}.F;}
        internal static uint ToBits(float f){return new FloatBits{F=f}.U;}
    }

    internal static class Or2XboxModel {
        const int NodeSize=56,GroupSize=20,FormatSize=44,MaterialSize=88;
        const uint TriangleList=5,TriangleStrip=6,QuadList=8,None=0xFFFFFFFF;
        static InvalidDataException Bad(string text){return new InvalidDataException(text);}

        // One part of the file; everything read from it is checked against its end.
        sealed class Part {
            internal readonly byte[] Data;readonly int start,length;
            internal Part(byte[] data,long start,long length){Data=data;this.start=(int)start;this.length=(int)length;}
            // The place in Data of `count` records of `size` bytes.
            internal int At(long offset,long count,long size,string what){if(offset<0||count<0||offset+count*size>length)throw Bad(what+" is outside the file");return start+(int)offset;}
            internal uint U32(long at){return BitConverter.ToUInt32(Data,At(at,1,4,"a record"));}
            internal int I32(long at){return (int)U32(at);}
        }
        // A part being written.
        sealed class Output {
            internal byte[] Data;internal int Length;
            internal Output(long capacity){Data=new byte[(int)Math.Min(capacity,64<<20)];}
            internal int Grow(long count) {
                if(Length+count>1<<30)throw Bad("the model is too large");
                if(Length+count>Data.Length)Array.Resize(ref Data,(int)Math.Max(Length+count,Data.Length+(long)Data.Length/2));
                int at=Length;Length+=(int)count;return at;
            }
            internal void Copy(Array from,int at,long count){int to=Grow(count);Buffer.BlockCopy(from,at,Data,to,(int)count);}  // (Grow may move Data)
            internal void U32(uint value){Patch(Grow(4),value);}
            internal void F32(double value){U32(FloatBits.ToBits((float)value));}
            internal void Patch(long at,uint v){int a=(int)at;Data[a]=(byte)v;Data[a+1]=(byte)(v>>8);Data[a+2]=(byte)(v>>16);Data[a+3]=(byte)(v>>24);}
            internal void Pad(int step){Grow((step-Length%step)%step);}  // (new bytes are zero)
        }

        // ---- textures
        struct TextureInfo {
            internal int Format,Mips,Width,Height;internal bool Cube;
            internal TextureInfo(uint word){Format=(int)(word>>8)&0xFF;Mips=Math.Max(1,(int)(word>>16)&0xF);Width=1<<(int)((word>>20)&0xF);Height=1<<(int)((word>>24)&0xF);Cube=(word&4)!=0;}
            internal bool Plain{get{return Format==0x06||Format==0x07;}}  // A8R8G8B8, X8R8G8B8
            // One face with all its levels, stored without gaps.
            internal long Size {get{
                int block=Format==0x0C?8:Format==0x0E||Format==0x0F?16:0;long total=0;
                if(block==0&&!Plain)throw Bad("texture format 0x"+Format.ToString("X2")+" is not supported");
                for(int level=0;level<Mips;level++) {
                    long w=Math.Max(1,Width>>level),h=Math.Max(1,Height>>level);
                    total+=block==0?w*h*4:(w+3)/4*((h+3)/4)*block;
                }
                return total;
            }}
        }
        // Morton order to plain rows: the address of a texel has the bits of x and y in turns, x first; the longer
        // side's remaining bits follow on top. Each level is stored on its own.
        static byte[] Unswizzle(byte[] data,int at,TextureInfo info,long size) {
            var result=new byte[size];int target=0;
            for(int level=0;level<info.Mips;level++) {
                int w=Math.Max(1,info.Width>>level),h=Math.Max(1,info.Height>>level),xMask=0,yMask=0,bit=1;
                for(int side=1;side<w||side<h;side<<=1){if(side<w){xMask|=bit;bit<<=1;}if(side<h){yMask|=bit;bit<<=1;}}
                for(int y=0,ya=0;y<h;y++,ya=(ya-yMask)&yMask)
                    for(int x=0,xa=0;x<w;x++,xa=(xa-xMask)&xMask,target+=4)Buffer.BlockCopy(data,at+(xa|ya)*4,result,target,4);
                at+=w*h*4;
            }
            return result;
        }
        // DXT1 blocks whose first colour isn't larger than the second can hold transparent texels (index 3).
        static bool HasHoles(byte[] data,int at,TextureInfo info) {
            if(info.Format!=0x0C)return false;
            for(int n=Math.Max(1,info.Width/4)*Math.Max(1,info.Height/4);n>0;n--,at+=8) {
                if(BitConverter.ToUInt16(data,at)>BitConverter.ToUInt16(data,at+2))continue;
                uint texels=BitConverter.ToUInt32(data,at+4);
                if((texels&(texels>>1)&0x55555555)!=0)return true;
            }
            return false;
        }
        // Writes one texture behind a marker in place of a DDS header (Or2Model skips it). Returns its size.
        static long WriteTexture(Output video,Part source,long at,ref uint word,out bool holes) {
            var info=new TextureInfo(word);long chain=info.Size,size=chain,step=chain;int faces=1;
            if(info.Cube) {
                // Cube maps: every face starts on 128 bytes. Only the full size is kept, because the game has no cube
                // map with smaller levels that would show how it wants them.
                if(info.Plain)throw Bad("a cube map without compression is not supported");
                word=(word&~0xF0000u)|0x10000;size=new TextureInfo(word).Size;step=(chain+127)/128*128;faces=6;
            }
            int marker=video.Grow(128);video.Patch(marker,0x20534444);  // "DDS "
            for(int face=0;face<faces;face++) {
                int from=source.At(at+face*step,1,chain,"a texture");
                if(info.Plain)video.Copy(Unswizzle(source.Data,from,info,chain),0,size);
                else video.Copy(source.Data,from,size);
            }
            holes=HasHoles(source.Data,source.At(at,1,chain,"a texture"),info);
            return size*faces;
        }

        // ---- draw parts: the game only takes triangle strips
        // Quad a,b,c,d -> b,b,a,c,d,d: the doubled ends join the quads, and the very last index isn't needed.
        static List<ushort> QuadsToStrip(ushort[] q) {
            var strip=new List<ushort>(q.Length/4*6);
            for(int i=0;i<q.Length;i+=4){strip.Add(q[i+1]);strip.Add(q[i+1]);strip.Add(q[i]);strip.Add(q[i+2]);strip.Add(q[i+3]);strip.Add(q[i+3]);}
            strip.RemoveAt(strip.Count-1);return strip;
        }
        // Joins triangles in their own order (it matters for transparent parts). One that shares the right edge with
        // the one before adds one index; otherwise a new run starts behind repeated indices.
        static List<ushort> TrianglesToStrip(ushort[] t) {
            var strip=new List<ushort>(t.Length*2);var run=new List<ushort>();var best=new List<ushort>();
            for(int i=0;i<t.Length;i+=(best.Count-2)*3) {
                best.Clear();
                for(int turn=0;turn<3;turn++){Run(t,i,turn,run);if(run.Count>best.Count){var other=best;best=run;run=other;}}
                if(strip.Count>0) {
                    // (once more when the run would start on an odd place: every second triangle is turned over)
                    strip.Add(strip[strip.Count-1]);strip.Add(best[0]);if(strip.Count%2!=0)strip.Add(best[0]);
                }
                strip.AddRange(best);
            }
            return strip;
        }
        // The strip that begins with the triangle at `first`, turned by `turn` corners, as long as the next one fits.
        static void Run(ushort[] t,int first,int turn,List<ushort> run) {
            run.Clear();for(int k=0;k<3;k++)run.Add(t[first+(turn+k)%3]);
            for(int i=first+3;i<t.Length;i+=3) {
                int n=run.Count;ushort p=run[n-2],q=run[n-1];if(n%2!=0){p=run[n-1];q=run[n-2];}
                if(t[i]==p&&t[i+1]==q)run.Add(t[i+2]);
                else if(t[i+1]==p&&t[i+2]==q)run.Add(t[i]);
                else if(t[i+2]==p&&t[i]==q)run.Add(t[i+1]);
                else break;
            }
        }

        // ---- vertices
        static int VertexSize(uint fvf,bool packed) {
            if(fvf==0)return packed?44:52;  // bump-mapped water: position, normal, two texture places, tangent
            return 12+((fvf&0x10)!=0?packed?4:12:0)+((fvf&0x40)!=0?4:0)+((fvf&0x80)!=0?4:0)+8*(int)((fvf>>8)&0xF);
        }
        static double Fraction(uint value,int bits){int v=(int)(value<<(32-bits))>>(32-bits);return Math.Max(-1.0,v/(double)((1<<(bits-1))-1));}
        // The normal is 11:11:10 signed fractions on the Xbox, three floats in the game. Water also changes its order:
        // the game reads the tangent before the second texture place.
        static void WriteVertices(Output video,byte[] data,int at,int count,int stride,bool water,bool c2c) {
            for(;count>0;count--,at+=stride) {
                uint normal=BitConverter.ToUInt32(data,at+12);
                video.Copy(data,at,12);video.F32(Fraction(normal&0x7FF,11));video.F32(Fraction((normal>>11)&0x7FF,11));video.F32(Fraction(normal>>22,10));
                if(!water)video.Copy(data,at+16,stride-16);
                else if(!c2c){video.Copy(data,at+16,8);video.Copy(data,at+32,12);video.Copy(data,at+24,8);}
                else{video.Copy(data,at+16,16);WriteAlong(video,data,at+32,video.Length-28);}
            }
        }
        // Coast 2 Coast's water keeps the order of the PC edition's (and of the XBLA game's own water), but holds the
        // direction across the ripples, of any length. The PC edition has the one along them, of length 1.
        static void WriteAlong(Output video,byte[] data,int across,int normal) {
            double x=BitConverter.ToSingle(data,across),y=BitConverter.ToSingle(data,across+4),z=BitConverter.ToSingle(data,across+8);
            double nx=BitConverter.ToSingle(video.Data,normal),ny=BitConverter.ToSingle(video.Data,normal+4),nz=BitConverter.ToSingle(video.Data,normal+8);
            double a=y*nz-z*ny,b=z*nx-x*nz,c=x*ny-y*nx,length=Math.Sqrt(a*a+b*b+c*c);
            if(length>0){a/=length;b/=length;c/=length;}
            video.F32(a);video.F32(b);video.F32(c);
        }

        // ---- materials
        static uint StageFlags(uint flags,bool holes) {
            if((flags&0xC00)!=0)throw Bad("unknown texture flags 0x"+flags.ToString("X"));
            uint result=(flags&0x3FF)|(((flags>>12)&0xFFFF)<<10)|(flags&0xF0000000);
            for(int shift=10;shift<=13;shift+=3) {
                uint mode=(result>>shift)&7;
                if(mode==5)result=(result&~(7u<<shift))|(3u<<shift);  // clamp to edge: only on the original Xbox
                else if(mode<1||mode>3)throw Bad("texture address mode "+mode+" is not supported");
            }
            if(holes&&((result>>13)&7)==1)result|=0x100;  // the game clamps V itself where a part stays inside 0..1
            return result;
        }
        static void WriteMaterials(Output system,Part source,long at,long count,long colours,bool[] holes) {
            source.At(at,count,MaterialSize,"the material table");var w=new uint[22];
            for(long i=0;i<count;i++) {
                for(int k=0;k<22;k++)w[k]=source.U32(at+i*MaterialSize+k*4);
                if(w[0]>=colours)throw Bad("a material uses a colour set that does not exist");
                for(int stage=2;stage<22;stage+=5) {
                    if(w[stage+4]==None){w[stage]=0x22400;w[stage+1]=0;w[stage+2]=0;continue;}
                    if(w[stage+4]>=holes.Length)throw Bad("a material uses a texture that does not exist");
                    w[stage]=StageFlags(w[stage],holes[w[stage+4]]);
                    float bias=FloatBits.ToFloat(w[stage+2]);  // sharpness: a fraction on the Xbox, a whole number here
                    if(!(bias>-16&&bias<16))throw Bad("unexpected texture sharpness");
                    w[stage+2]=(uint)(int)bias;
                }
                foreach(uint word in w)system.U32(word);
            }
        }

        // ---- objects
        sealed class Layout{internal uint Fvf,Kind;internal int Streams,Stride,IndexAt,IndexCount,VertexBytes;internal int[] VertexAt;internal readonly List<ushort> Strips=new List<ushort>();internal int IndexRecord;}
        // An object that is written, up to what lies behind all objects: its matrices and index data.
        sealed class Model{internal uint[] Record;internal int MatricesAt;internal long Matrices;internal uint Formats,Parts,Materials,Colours;internal Layout[] Layouts;}

        // The node count isn't stored: the child and next links from node 0 must cover all of 0..n-1.
        static int CountNodes(Part source,long at) {
            var open=new Stack<int>();var seen=new HashSet<int>();open.Push(0);int last=0;
            while(open.Count>0) {
                int index=open.Pop();if(!seen.Add(index))throw Bad("node "+index+" is linked twice");
                source.At(at+(long)index*NodeSize,1,NodeSize,"node "+index);last=Math.Max(last,index);
                int child=source.I32(at+(long)index*NodeSize+32),next=source.I32(at+(long)index*NodeSize+36);
                if(next>=0)open.Push(next);if(child>=0)open.Push(child);
            }
            if(last+1!=seen.Count)throw Bad("the node links do not cover all nodes");
            return seen.Count;
        }

        // Vertex format `i` of an object (q: its record): where its vertices and indices lie.
        static Layout ReadLayout(Part source,Part vertices,uint[] q,int i) {
            long at=q[12]+(long)i*FormatSize;
            var f=new Layout{Fvf=source.U32(at+32),Kind=source.U32(at+40)};
            uint streams=source.U32(at),indexBytes=source.U32(at+24),vertexBytes=source.U32(at+28),stride=source.U32(at+36);
            if(streams<1||streams>4)throw Bad("unexpected number of vertex streams: "+streams);
            bool known=stride==VertexSize(f.Fvf,true)&&(f.Kind==3?f.Fvf==0:f.Kind!=1&&(f.Fvf&0x10)!=0);  // (kind 3: water)
            if(!known)throw Bad("vertex layout 0x"+f.Fvf.ToString("X")+" of kind "+f.Kind+" and "+stride+" bytes is not supported");
            if(vertexBytes%stride!=0||indexBytes%2!=0)throw Bad("vertex or index data is not whole");
            f.Streams=(int)streams;f.Stride=(int)stride;f.VertexAt=new int[streams];
            f.IndexAt=source.At(source.U32(source.U32(q[1]+(long)i*4)+4L),indexBytes,1,"index data");f.IndexCount=(int)(indexBytes/2);
            for(int k=0;k<streams;k++)f.VertexAt[k]=vertices.At(source.U32(source.U32(q[2]+(long)i*16+k*4)+4L),vertexBytes,1,"vertex data");
            f.VertexBytes=(int)vertexBytes;
            return f;
        }

        static Model WriteObject(Output system,Output video,Part source,Part vertices,long recordAt,bool[] holes) {
            var q=new uint[15];for(int i=0;i<15;i++)q[i]=source.U32(recordAt+i*4);
            var h=new uint[13];for(int i=0;i<13;i++)h[i]=source.U32(q[5]+(long)i*4);
            if(h[0]!=0x30||q[7]!=q[5]+0x30)throw Bad("not a model of the original Xbox OutRun 2");
            uint formats=h[9],materials=h[10],colours=h[11];
            if(formats>64||materials>4096||colours>4096)throw Bad("unreasonable counts in a model header");
            var model=new Model{Record=new uint[15],Formats=formats,Materials=materials,Colours=colours,Layouts=new Layout[formats]};var record=model.Record;

            // nodes
            int nodes=CountNodes(source,q[7]);long lists=0;record[7]=(uint)system.Length;
            for(int i=0;i<nodes;i++) {
                long at=q[7]+(long)i*NodeSize;uint flags=source.U32(at);
                model.Matrices=Math.Max(model.Matrices,source.I32(at+28)+1L);lists=Math.Max(lists,source.I32(at+40)+1L);
                if((flags&~0xDEFu)!=0)throw Bad("unknown node flags 0x"+flags.ToString("X"));  // (0xDEF: seen in the game's own stages)
                for(int k=11;k<14;k++)if(source.I32(at+k*4)!=-1)throw Bad("a node has extra detail levels");
                int copy=system.Length;system.Copy(source.Data,source.At(at,1,NodeSize,"a node"),NodeSize);
                if((flags&0x20)==0){if(source.I32(at+24)!=0)throw Bad("a node has an animation channel but is not animated");system.Patch(copy+24,None);}
            }
            model.MatricesAt=model.Matrices>0?source.At(q[4],model.Matrices,64,"the matrix table"):0;

            // draw lists { first group, groups } and draw groups { format, first opaque part, first transparent part, counts }
            record[8]=(uint)system.Length;system.Copy(source.Data,source.At(q[8],lists,8,"the draw lists"),lists*8);
            long groups=0,parts=0;
            for(long i=0;i<lists;i++) {
                int first=source.I32(q[8]+i*8);uint count=source.U32(q[8]+i*8+4);
                if(first>=0)groups=Math.Max(groups,first+(long)count);else if(count!=0)throw Bad("a draw list has groups but no first group");
            }
            record[9]=(uint)system.Length;system.Copy(source.Data,source.At(q[9],groups,GroupSize,"the draw groups"),groups*GroupSize);
            for(long i=0;i<groups;i++)for(int k=1;k<3;k++) {
                int first=source.I32(q[9]+i*GroupSize+k*4);uint count=source.U32(q[9]+i*GroupSize+8+k*4);
                if(first>=0)parts=Math.Max(parts,first+(long)count);else if(count!=0)throw Bad("a draw group counts parts but has no first part");
            }
            source.At(q[10],parts,16,"the draw parts");model.Parts=(uint)parts;
            var format=new int[parts];for(int i=0;i<parts;i++)format[i]=-1;
            for(long i=0;i<groups;i++) {
                uint f=source.U32(q[9]+i*GroupSize);if(f>=formats)throw Bad("a draw group uses a vertex format that does not exist");
                for(int k=1;k<3;k++) {
                    int first=source.I32(q[9]+i*GroupSize+k*4);if(first<0)continue;
                    for(uint n=source.U32(q[9]+i*GroupSize+8+k*4);n>0;n--,first++) {
                        if(format[first]!=-1&&format[first]!=f)throw Bad("a draw part is used with two vertex formats");
                        format[first]=(int)f;
                    }
                }
            }

            // vertex formats
            for(int i=0;i<formats;i++)model.Layouts[i]=ReadLayout(source,vertices,q,i);

            // draw parts, each with one primitive { type, first index, triangles or quads, - }
            var primitives=new uint[parts*3];var stamp=new int[65536];record[10]=(uint)system.Length;
            for(int i=0;i<parts;i++) {
                if(format[i]<0)throw Bad("draw part "+i+" belongs to no draw group");
                long at=q[10]+(long)i*16;uint first=source.U32(at),material=source.U32(at+4);long primitive=q[11]+(long)source.U32(at+8)*16;
                if(source.U32(at+12)!=1)throw Bad("a draw part has "+source.U32(at+12)+" primitives");
                if(material>=materials)throw Bad("a draw part uses a material that does not exist");
                var f=model.Layouts[format[i]];
                uint type=source.U32(primitive),start=source.U32(primitive+4);long amount=source.U32(primitive+8);
                if(type!=TriangleList&&type!=TriangleStrip&&type!=QuadList)throw Bad("primitive type "+type+" is not supported");
                if(amount==0)throw Bad("a draw part has no primitives");
                long count=type==TriangleList?amount*3:type==QuadList?amount*4:amount+2;
                if(start+count>f.IndexCount)throw Bad("a draw part reads past its index data");
                var indices=new ushort[count];Buffer.BlockCopy(source.Data,f.IndexAt+(int)start*2,indices,0,(int)count*2);

                // The sphere round its vertices: the centre of their box, and the largest distance from it.
                double xl=0,yl=0,zl=0,xh=0,yh=0,zh=0,far=0;int distinct=0;
                for(int pass=0;pass<2;pass++) {
                    double cx=(xl+xh)/2,cy=(yl+yh)/2,cz=(zl+zh)/2;
                    for(int n=0;n<indices.Length;n++) {
                        if(pass==0){if(stamp[indices[n]]==i+1)continue;stamp[indices[n]]=i+1;distinct++;}
                        long v=((long)first+indices[n])*f.Stride;if(v+12>f.VertexBytes)throw Bad("a draw part uses a vertex that does not exist");
                        int p=f.VertexAt[0]+(int)v;double x=BitConverter.ToSingle(source.Data,p),y=BitConverter.ToSingle(source.Data,p+4),z=BitConverter.ToSingle(source.Data,p+8);
                        if(pass==1){double dx=x-cx,dy=y-cy,dz=z-cz;far=Math.Max(far,Math.Sqrt(dx*dx+dy*dy+dz*dz));continue;}
                        if(distinct==1){xl=xh=x;yl=yh=y;zl=zh=z;continue;}
                        xl=Math.Min(xl,x);xh=Math.Max(xh,x);yl=Math.Min(yl,y);yh=Math.Max(yh,y);zl=Math.Min(zl,z);zh=Math.Max(zh,z);
                    }
                }
                system.U32(first);system.U32(material);system.U32((uint)i);system.U32(1);
                system.F32((xl+xh)/2);system.F32((yl+yh)/2);system.F32((zl+zh)/2);system.F32(far);
                var strip=type==TriangleList?TrianglesToStrip(indices):type==QuadList?QuadsToStrip(indices):new List<ushort>(indices);
                primitives[i*3]=(uint)f.Strips.Count;primitives[i*3+1]=(uint)strip.Count-2;primitives[i*3+2]=(uint)distinct/3;
                f.Strips.AddRange(strip);
            }
            record[11]=(uint)system.Length;
            for(int i=0;i<parts;i++){system.U32(TriangleStrip);for(int k=0;k<3;k++)system.U32(primitives[i*3+k]);}

            record[13]=(uint)system.Length;WriteMaterials(system,source,q[13],materials,colours,holes);
            record[14]=(uint)system.Length;int colour=source.At(q[14],colours,68,"the material colours");
            for(int i=0;i<colours;i++){system.Copy(source.Data,colour+i*68,68);system.U32(0);}
            WriteBuffers(system,video,source,model,false);return model;
        }
        // The vertex formats and what follows them: the game's own table, vertex and index buffers.
        static void WriteBuffers(Output system,Output video,Part source,Model model,bool c2c) {
            var record=model.Record;uint formats=model.Formats;
            record[12]=(uint)system.Length;
            foreach(var f in model.Layouts) {
                int size=VertexSize(f.Fvf,false);system.U32((uint)f.Streams);system.Grow(20);system.U32((uint)f.Strips.Count*2);
                system.U32((uint)(f.VertexBytes/f.Stride*size));system.U32(f.Fvf);system.U32((uint)size);system.U32(f.Kind);
            }
            record[3]=(uint)system.Length;system.Grow((long)formats*model.Materials*24);  // filled in by the game
            // Vertex buffers: a table of four records a format, then the records { 0, place, 0 }.
            record[2]=(uint)system.Length;uint records=(uint)system.Length+formats*16;
            for(uint i=0;i<formats*4;i++)system.U32(records+i*12);
            foreach(var f in model.Layouts)for(int k=0;k<4;k++) {
                int at=system.Grow(12);if(k>=f.Streams)continue;
                video.Pad(16);system.Patch(at+4,(uint)video.Length);
                WriteVertices(video,source.Data,f.VertexAt[k],f.VertexBytes/f.Stride,f.Stride,f.Kind==3,c2c);
            }
            record[1]=(uint)system.Length;records=(uint)system.Length+formats*4;
            for(uint i=0;i<formats;i++)system.U32(records+i*12);
            foreach(var f in model.Layouts)f.IndexRecord=system.Grow(12);
        }

        // An object of Coast 2 Coast: the PC edition's records already, so most of it is copied. Or2ModelCheck looks at
        // what the records say; here it is only checked that they lie in the file.
        static Model WriteC2cObject(Output system,Output video,Part source,Part vertices,long recordAt,bool[] holes) {
            var q=new uint[15];for(int i=0;i<15;i++)q[i]=source.U32(recordAt+i*4);
            var h=new uint[13];for(int i=0;i<13;i++)h[i]=source.U32(q[5]+(long)i*4);
            // The header names the object's tables again: by their place in the file, or in one old file (Deep Lake's sky)
            // from the header on.
            if(h[0]!=q[7]&&q[5]+h[0]!=q[7])throw Bad("not a model of the original Xbox Coast 2 Coast");
            uint formats=h[9],parts=h[10],materials=h[11],colours=h[12];
            if(formats>64||materials>4096||colours>4096)throw Bad("unreasonable counts in a model header");
            var model=new Model{Record=new uint[15],Formats=formats,Parts=parts,Materials=materials,Colours=colours,Layouts=new Layout[formats]};var record=model.Record;
            Func<uint,long,int,string,uint> copy=(from,count,size,what)=>{uint to=(uint)system.Length;int at=source.At(from,count,size,what);system.Copy(source.Data,at,count*size);return to;};

            int nodes=CountNodes(source,q[7]);long lists=0,groups=0,primitives=0;
            for(int i=0;i<nodes;i++) {
                long at=q[7]+(long)i*NodeSize;model.Matrices=Math.Max(model.Matrices,source.I32(at+28)+1L);
                for(int k=10;k<14;k++)lists=Math.Max(lists,source.I32(at+k*4)+1L);  // (its own list, and its detail levels')
            }
            model.MatricesAt=model.Matrices>0?source.At(q[4],model.Matrices,64,"the matrix table"):0;
            source.At(q[8],lists,8,"the draw lists");source.At(q[10],parts,32,"the draw parts");
            for(long i=0;i<lists;i++)if(source.I32(q[8]+i*8)>=0)groups=Math.Max(groups,(long)source.U32(q[8]+i*8)+source.U32(q[8]+i*8+4));
            for(long i=0;i<parts;i++)primitives=Math.Max(primitives,(long)source.U32(q[10]+i*32+8)+source.U32(q[10]+i*32+12));
            record[7]=copy(q[7],nodes,NodeSize,"the nodes");
            for(int i=0;i<nodes;i++)if((source.U32(q[7]+(long)i*NodeSize)&0x20)==0)system.Patch(record[7]+(long)i*NodeSize+24,None);  // (as in WriteObject)
            record[8]=copy(q[8],lists,8,"the draw lists");record[9]=copy(q[9],groups,GroupSize,"the draw groups");
            record[10]=copy(q[10],parts,32,"the draw parts");record[11]=copy(q[11],primitives,16,"the primitives");
            // The PC edition marks every texture with transparent texels like this: the game then clamps V itself where a
            // part stays inside 0..1. (It marks some others too, which nothing on the disc tells.)
            record[13]=copy(q[13],materials,MaterialSize,"the material table");
            for(long i=0;i<materials;i++)for(int stage=2;stage<22;stage+=5) {
                long at=i*MaterialSize+stage*4;uint texture=source.U32(q[13]+at+16);
                if(texture==None)continue;if(texture>=holes.Length)throw Bad("a material uses a texture that does not exist");
                if(holes[texture])system.Patch(record[13]+at,source.U32(q[13]+at)|0x100);
            }
            record[14]=copy(q[14],colours,72,"the material colours");
            for(int i=0;i<formats;i++) {
                var f=model.Layouts[i]=ReadLayout(source,vertices,q,i);
                var indices=new ushort[f.IndexCount];Buffer.BlockCopy(source.Data,f.IndexAt,indices,0,f.IndexCount*2);f.Strips.AddRange(indices);
            }
            WriteBuffers(system,video,source,model,true);return model;
        }

        // An inflated *_SMT of OutRun 2 or *_pmt of Coast 2 Coast for the Xbox -> an inflated container version 10 (*_pmt),
        // laid out as the PC edition's.
        static byte[] ToPc(byte[] file) {
            if(file.Length<0x10+24)throw Bad("file too short");
            uint objects=BitConverter.ToUInt32(file,0),textures=BitConverter.ToUInt32(file,4);
            long systemSize=BitConverter.ToUInt32(file,8),videoSize=BitConverter.ToUInt32(file,12);
            if(0x10+systemSize+videoSize>file.Length)throw Bad("file is shorter than its header says");
            var from=new Part(file,0x10,systemSize);var pictures=new Part(file,0x10+systemSize,videoSize);
            if(from.U32(4)!=objects||from.U32(8)!=textures)throw Bad("object or texture count does not match");
            if(objects<1||objects>1024||textures>4096)throw Bad("unreasonable counts in the file header");
            int table=24+(int)objects*60+4+(int)textures*4;
            if(from.U32(table)!=0x30525058)throw Bad("texture table not found");  // "XPR0"
            int tableSize=12+(int)textures*20,headers=table+tableSize;
            var system=new Output(systemSize+systemSize/2);var video=new Output(videoSize+videoSize/3+textures*256);
            system.Grow(headers+objects*52);system.Patch(4,objects);system.Patch(8,textures);system.Patch(table,0x30525058);

            var holes=new bool[textures];long end=0;
            for(int i=0;i<textures;i++) {
                int at=table+12+i*20;uint word=from.U32(at+12);
                if(from.U32(at)!=0x00040001)throw Bad("texture record "+i+" has an unknown type");
                video.Pad(128);int place=video.Length;long size=WriteTexture(video,pictures,from.U32(at+4),ref word,out holes[i]);
                system.Patch(at,0x00040001);system.Patch(at+4,(uint)place);system.Patch(at+12,word);system.Patch(at+16,(uint)size);end=place+128+size;
            }
            system.Patch(table+4,(uint)(end+tableSize));system.Patch(table+8,(uint)tableSize);

            // OutRun 2 has a shorter model header (0x30 bytes) with the nodes right behind it.
            uint first=from.U32(24+20);bool c2c=from.U32(first)!=0x30||from.U32(24+28)!=first+0x30;
            var models=new Model[objects];
            for(int i=0;i<objects;i++)models[i]=c2c?WriteC2cObject(system,video,from,pictures,24+i*60,holes):WriteObject(system,video,from,pictures,24+i*60,holes);
            // Behind all objects: their matrices, then their index data.
            system.Pad(16);
            foreach(var m in models){m.Record[4]=(uint)system.Length;system.Copy(file,m.MatricesAt,m.Matrices*64);}
            foreach(var m in models)foreach(var f in m.Layouts) {
                system.Pad(16);system.Patch(f.IndexRecord+4,(uint)system.Length);
                system.Copy(f.Strips.ToArray(),0,f.Strips.Count*2L);
            }
            system.Pad(16);video.Pad(16);
            for(int i=0;i<objects;i++) {
                var m=models[i];var r=m.Record;int header=headers+i*52;r[5]=r[6]=(uint)header;
                var words=new uint[]{r[7],r[4],r[8],r[9],r[10],r[11],r[12],r[13],r[14],m.Formats,m.Parts,m.Materials,m.Colours};
                for(int k=0;k<13;k++)system.Patch(header+k*4,words[k]);
                for(int k=0;k<15;k++)system.Patch(24+i*60+k*4,r[k]);
            }
            var result=new Output(16L+system.Length+video.Length);
            result.U32(objects);result.U32(textures);result.U32((uint)system.Length);result.U32((uint)video.Length);
            result.Copy(system.Data,0,system.Length);result.Copy(video.Data,0,video.Length);
            return result.Data;
        }

        // An inflated Xbox model -> an inflated *_smt of the XBLA game, checked. `nodes`: of each object.
        internal static byte[] Convert(byte[] file,out int[] nodes) {
            byte[] result=Or2Model.Convert(ToPc(file),true);
            nodes=new Or2ModelCheck(result).Run();return result;
        }
    }
    // Follows everything the XBLA game follows when it loads and draws an inflated *_smt (version 13), and refuses the
    // model at the first place that leaves its block (check_smt13.py). Shares no code with the converter on purpose.
    internal sealed class Or2ModelCheck {
        struct Claim{internal long Start,End;internal string Name;}
        readonly byte[] data;readonly long systemSize,videoSize,video;readonly uint objects,textures;
        readonly List<Claim> usedSystem=new List<Claim>(),usedVideo=new List<Claim>();
        internal Or2ModelCheck(byte[] data) {
            this.data=data;Need(data.Length>=40,"file too short");
            objects=BitConverter.ToUInt32(data,0);textures=BitConverter.ToUInt32(data,4);systemSize=BitConverter.ToUInt32(data,8);videoSize=BitConverter.ToUInt32(data,12);video=16+systemSize;
            Need(video+videoSize==data.Length,"file size does not match its header");
        }
        static void Need(bool condition,string text){if(!condition)throw new InvalidDataException("the converted model is not usable: "+text);}
        // `count` words of the system part.
        uint[] Words(long at,int count,string what) {
            Need(at%4==0,what+" is not on a 4-byte boundary");Need(at>=24&&at+count*4L<=systemSize,what+" is outside the system part");
            var words=new uint[count];Buffer.BlockCopy(data,16+(int)at,words,0,count*4);return words;
        }
        uint Big32(long at){int p=(int)(video+at);return (uint)(data[p]<<24|data[p+1]<<16|data[p+2]<<8|data[p+3]);}
        // Marks a block as used; blocks must not overlap (checked at the end).
        void Use(List<Claim> blocks,long start,long size,string what) {
            Need(start>=0&&start+size<=(blocks==usedVideo?videoSize:systemSize),what+" runs past the end of its part");
            if(size>0)blocks.Add(new Claim{Start=start,End=start+size,Name=what});
        }
        void Table(uint at,long count,int size,string what){Need(at%4==0&&(count==0||at>=24),what+" is outside the system part");Use(usedSystem,at,count*size,what);}
        static void NoOverlap(List<Claim> blocks) {
            blocks.Sort((a,b)=>a.Start.CompareTo(b.Start));
            for(int i=1;i<blocks.Count;i++)Need(blocks[i].Start>=blocks[i-1].End,blocks[i].Name+" overlaps "+blocks[i-1].Name);
        }

        // Returns the number of nodes of each object.
        internal int[] Run() {
            Need(objects>=1&&objects<=1024,"object count "+objects);Need(textures<=4096,"texture count "+textures);
            Need(BitConverter.ToUInt32(data,20)==objects&&BitConverter.ToUInt32(data,24)==textures,"the counts in the system part differ from the file header");
            Textures();
            var nodes=new int[objects];for(int i=0;i<objects;i++)nodes[i]=Object(i);
            NoOverlap(usedSystem);NoOverlap(usedVideo);return nodes;
        }

        void Textures() {
            long pointers=24+objects*60+4,table=pointers+textures*4;
            Need(Words(table,1,"texture table")[0]==0x30525058,"texture table not found");
            Use(usedSystem,0,table+12+textures*20,"file tables");
            for(int i=0;i<textures;i++) {
                string what="texture "+i;var record=Words(table+12+i*20,5,what);  // { type, place, 0, format, size }
                Need(record[0]==0x00040001,what+" has a wrong type");
                uint at=Words(pointers+i*4,1,what)[0];Use(usedSystem,at,52,what+" header");
                var header=Words(at,13,what+" header");for(int k=0;k<13;k++){uint v=header[k];header[k]=v<<24|(v&0xFF00)<<8|(v>>8)&0xFF00|v>>24;}
                Need(record[1]%4096==0,what+" is not on a 4096-byte boundary");Need(header[0]==3,what+" header is not a texture header");
                Use(usedVideo,record[1],TextureBytes(header,record[3],what),what);
            }
        }
        // The size of a tiled texture, from the Xbox 360 texture words themselves.
        static long TextureBytes(uint[] header,uint word,string what) {
            int width=(int)(header[9]&0x1FFF)+1,height=(int)((header[9]>>13)&0x1FFF)+1,mips=(int)((header[11]>>6)&15)+1,gpu=(int)header[8]&0x3F;
            Need(width==1<<(int)((word>>20)&15)&&height==1<<(int)((word>>24)&15),what+" size differs between its two records");
            Need(mips==Math.Max(1,(int)(word>>16)&15),what+" level count differs between its two records");
            Need(gpu==6||gpu==18||gpu==19||gpu==20,what+" has GPU format "+gpu);
            Need(((header[7]>>22)&0x1FF)*32>=width,what+" row length is smaller than the picture");
            int side=gpu==6?1:4,bytes=gpu==6?4:gpu==18?8:16;long total=0;
            for(int level=0;level<mips;level++) {
                long w=Math.Max(1,width>>level),h=Math.Max(1,height>>level);
                long across=((w+side-1)/side+31)/32*32,down=((h+side-1)/side+31)/32*32;
                total+=(across*down*bytes+4095)/4096*4096;
                if(Math.Min(w,h)<=16)break;  // the small levels share one block
            }
            return ((header[12]>>9)&3)==3?total*6:total;
        }

        int Object(int number) {
            string name="object "+number+" ";var q=Words(24+number*60L,15,name+"record");var h=Words(q[5],13,name+"header");
            Use(usedSystem,q[5],52,name+"header");Need(q[6]==q[5],name+"has two headers");
            uint formats=h[9],parts=h[10],materials=h[11],colours=h[12];
            Need(formats>0&&formats<=64&&materials>0&&materials<=4096&&colours>0&&colours<=4096,name+"has unreasonable counts");
            bool same=h[0]==q[7]&&h[1]==q[4];for(int k=2;k<9;k++)same&=h[k]==q[k+6];
            Need(same,name+"record and header differ");

            long lists,matrices;int nodes=Nodes(q[7],name,out lists,out matrices);
            Table(q[7],nodes,56,name+"nodes");Table(q[8],lists,8,name+"draw lists");
            if(matrices>0){Need(q[4]%16==0,name+"matrices are not on a 16-byte boundary");Table(q[4],matrices,64,name+"matrices");}
            long groups=0;
            for(long i=0;i<lists;i++) {
                var list=Words(q[8]+i*8,2,name+"draw list");
                if((int)list[0]<0){Need(list[1]==0,name+"draw list "+i+" has no first group");continue;}
                Need(list[1]>0,name+"draw list "+i+" is empty");groups=Math.Max(groups,(long)list[0]+list[1]);
            }
            Table(q[9],groups,20,name+"draw groups");Table(q[10],parts,32,name+"draw parts");Table(q[13],materials,88,name+"materials");
            Table(q[14],colours,72,name+"colours");Table(q[12],formats,44,name+"vertex formats");Table(q[3],(long)formats*materials,24,name+"runtime table");
            Table(q[2],formats,16,name+"vertex buffer table");Table(q[1],formats,4,name+"index buffer table");

            var indexAt=new long[formats];var indices=new long[formats];var vertices=new long[formats];
            for(int i=0;i<formats;i++)Format(q,i,name+"format "+i+" ",out indexAt[i],out indices[i],out vertices[i]);
            for(int i=0;i<materials;i++)Material(Words(q[13]+i*88L,22,name+"material"),colours,name+"material "+i+" ");

            var seen=new bool[parts];long primitives=0;
            for(long g=0;g<groups;g++) {
                var group=Words(q[9]+g*20,5,name+"draw group");  // { format, first opaque, first transparent, counts }
                Need(group[0]<formats,name+"group "+g+" uses format "+group[0]);uint f=group[0];
                for(int side=1;side<3;side++) {
                    long first=(int)group[side],count=group[side+2];
                    if(first<0){Need(first==-1&&count==0,name+"group "+g+" counts parts without a first part");continue;}
                    Need(first+count<=parts,name+"group "+g+" uses parts past the end");
                    for(long i=first;i<first+count;i++) {
                        seen[i]=true;string what=name+"part "+i+" ";var part=Words(q[10]+i*32,4,what);  // { first vertex, material, primitives }
                        Need(part[1]<materials,what+"uses material "+part[1]);Need(part[3]>=1,what+"has no primitive");
                        primitives=Math.Max(primitives,(long)part[2]+part[3]);
                        for(long e=part[2];e<(long)part[2]+part[3];e++) {
                            var primitive=Words(q[11]+e*16,4,what+"primitive");  // { type, first index, triangles, - }
                            Need(primitive[0]==6,what+"is not a triangle strip");Need(primitive[2]>0,what+"is empty");
                            long from=primitive[1],to=from+primitive[2]+2;int highest=0;
                            Need(to<=indices[f],what+"reads past the index data");
                            for(int p=(int)(video+indexAt[f]+from*2),n=(int)(to-from);n>0;n--,p+=2)highest=Math.Max(highest,data[p]<<8|data[p+1]);
                            Need((long)part[0]+highest<vertices[f],what+"reads a vertex that does not exist");
                        }
                    }
                }
            }
            foreach(bool one in seen)Need(one,name+"has parts that belong to no group");
            Table(q[11],primitives,16,name+"primitives");
            return nodes;
        }

        int Nodes(uint at,string name,out long lists,out long matrices) {
            var open=new Stack<int>();var seen=new HashSet<int>();open.Push(0);int last=0;lists=matrices=0;
            while(open.Count>0) {
                int index=open.Pop();Need(seen.Add(index),name+"node "+index+" is linked twice");last=Math.Max(last,index);
                var node=Words(at+index*56L,14,name+"node");string what=name+"node "+index;
                for(int k=1;k<5;k++)Need(Math.Abs(FloatBits.ToFloat(node[k]))<1e7f,what+" has a wild sphere");
                Need(FloatBits.ToFloat(node[4])>=0,what+" has a negative radius");
                Need((int)node[10]>=0,what+" has no draw list");
                for(int k=11;k<14;k++)Need((int)node[k]>=-1,what+" has a wrong detail level");
                for(int k=10;k<14;k++)lists=Math.Max(lists,(int)node[k]+1L);  // (its own list, and its detail levels')
                matrices=Math.Max(matrices,(int)node[7]+1L);
                for(int k=8;k<10;k++)if(node[k]!=0xFFFFFFFF){Need((int)node[k]>=0,what+" has a wrong link");open.Push((int)node[k]);}
            }
            Need(last+1==seen.Count,name+"nodes are not all linked");return seen.Count;
        }

        static int VertexSize(uint fvf,uint kind) {
            if(kind==3)return fvf==0?52:0;
            switch(fvf){case 0x012:return 24;case 0x052:return 28;case 0x112:return 32;case 0x152:return 36;case 0x212:return 40;case 0x252:return 44;case 0x312:return 48;}
            return 0;
        }
        void Format(uint[] q,int number,string name,out long indexAt,out long indices,out long vertices) {
            var w=Words(q[12]+number*44L,11,name);uint streams=w[0],indexBytes=w[6],vertexBytes=w[7],stride=w[9];
            Need(streams>=1&&streams<=4,name+"has "+streams+" vertex streams");Need(w[10]==0||w[10]==2||w[10]==3,name+"has kind "+w[10]);
            Need(stride!=0&&stride==VertexSize(w[8],w[10]),name+"vertex size "+stride+" does not fit 0x"+w[8].ToString("X"));
            Need(indexBytes%2==0,name+"has an odd index size");Need(vertexBytes%stride==0&&vertexBytes>0,name+"vertex data is not whole vertices");
            Need(vertexBytes/stride<=0x10000*64,name+"has too many vertices");
            uint record=Words(q[1]+number*4L,1,name)[0];var index=Words(record,3,name+"index record");  // { 0, place, header }
            Use(usedSystem,record,12,name+"index record");Use(usedSystem,index[2],32,name+"index header");Use(usedVideo,index[1],indexBytes,name+"indices");
            Need(index[1]%2==0,name+"indices are not on a 2-byte boundary");
            for(int k=0;k<streams;k++) {
                record=Words(q[2]+number*16L+k*4,1,name)[0];var buffer=Words(record,3,name+"vertex record");
                Use(usedSystem,record,12,name+"vertex record");Use(usedSystem,buffer[2],32,name+"vertex header");Use(usedVideo,buffer[1],vertexBytes,name+"vertices");
                Need(buffer[1]%4==0,name+"vertices are not on a 4-byte boundary");
                for(long v=buffer[1];v<(long)buffer[1]+vertexBytes;v+=stride)for(int c=0;c<6;c++)
                    if(!(Math.Abs(FloatBits.ToFloat(Big32(v+c*4)))<(c<3?1e6:1.0100001)))Need(false,name+"has a wild vertex "+(c<3?"position":"normal"));
            }
            indexAt=index[1];indices=indexBytes/2;vertices=vertexBytes/stride;
        }
        void Material(uint[] w,uint colours,string what) {
            Need(w[0]<colours,what+"uses colour set "+w[0]+" of "+colours);
            Need(((w[1]>>8)&15)<=10&&((w[1]>>12)&15)<=10&&((w[1]>>16)&7)<=4,what+"has a wrong blend mode");
            for(int stage=2;stage<22;stage+=5) {
                uint flags=w[stage],bias=w[stage+2],texture=w[stage+4],u=(flags>>10)&7,v=(flags>>13)&7;if(texture==0xFFFFFFFF)continue;
                Need(texture<textures,what+"uses texture "+texture+" of "+textures);
                Need(u>=1&&u<=5&&v>=1&&v<=5,what+"has a wrong address mode");Need(((flags>>21)&31)<=12,what+"has a wrong texture operation");
                Need(bias<16||bias>0xFFFFFFF0,what+"has a wrong sharpness");
            }
        }
    }
}
