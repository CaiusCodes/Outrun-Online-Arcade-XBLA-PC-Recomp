using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Runtime.ExceptionServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

// Scud Race and Daytona courses from the player's own OutRun 2 disc image for the original Xbox (GitHub issue #8,
// docs/EXTRA-COURSES.md): the bonus stages 6A-6D and 7A-7C. A port of tools/scud_daytona/make_set.py and what it uses,
// checked byte for byte against it with tools/compare_or2_import.py.
//
// The game has no stage numbers for these stages, so each borrows the one of an OutRun 2 stage while its route runs
// (src/extra_routes.cpp). Its folder Stage\6A has the files under the borrowed stage's names (cs_CS_LAKE_smt.sz), and
// Scripts\csc_data_scud.bin or csc_data_daytona.bin holds the route: stage order, times, start places, lanes.
//
// C# 5 (the .NET Framework compiler).
namespace Outrun.Setup {
    internal static class Or2XboxCourses {
        enum Kind{Model,Visibility,Collision,Table}
        sealed class StageFile {
            internal readonly string Source,Target;internal readonly Kind Kind;internal readonly bool Needed;
            internal StageFile(string source,string target,Kind kind,bool needed=true){Source=source;Target=target;Kind=kind;Needed=needed;}
        }
        // Name on the disc ('#' = the stage), name in the game ('#' = the borrowed stage). A visibility file follows its model.
        static readonly StageFile[] StageFiles={
            new StageFile("CS_CS_#_SMT.GZ","cs_CS_#_smt.sz",Kind.Model),new StageFile("CS_ENV_#_SMT.GZ","cs_ENV_#_smt.sz",Kind.Model),
            new StageFile("OBJ_COURSE_OBJ_SKY_#_SMT.GZ","obj_course_obj_sky_#_smt.sz",Kind.Model),
            new StageFile("OBJ_COURSE_OBJ_CS_#_SMT.GZ","obj_course_obj_cs_#_smt.sz",Kind.Model,false),  // (only 6A and 7B have it)
            new StageFile("CS_CS_#_SIN.GZ","cs_CS_#_bin.sz",Kind.Visibility),new StageFile("CS_ENV_#_SIN.GZ","cs_ENV_#_bin.sz",Kind.Visibility),
            new StageFile("COLI_CS_#_BIN.GZ","coli_CS_#_bin.sz",Kind.Collision),new StageFile("MAYA_SPL_#_BIN.GZ","maya_spl_#_bin.sz",Kind.Table),
            new StageFile("SCN_ENV_FOG_#_BIN.GZ","scn_env_fog_#_bin.sz",Kind.Table),new StageFile("SCN_ENV_SUN_#_BIN.GZ","scn_env_sun_#_bin.sz",Kind.Table)};
        static readonly string[] CourseSources={"SCRIPTDATA.BIN","CSCDATA.BIN","default.xbe"};
        // Stage -> the OutRun 2 stage it borrows its number and file names from (src/extra_routes.cpp).
        static readonly Dictionary<string,string> Borrowed=new Dictionary<string,string>{
            {"6A","LAKE"},{"6B","INDU"},{"6C","ALPI"},{"6D","SNOW"},{"7B","CLOU"},{"7C","CAST"},{"7A","FORE"}};

        static string Problem(XboxImage image) {
            var needed=CourseSources.Concat(Borrowed.Keys.SelectMany(c=>StageFiles.Where(f=>f.Needed).Select(f=>f.Source.Replace("#",c)))).ToList();
            var missing=needed.Where(n=>!image.Has(n)).ToList();
            if(missing.Count==needed.Count-1)return ExtraTexts.Say(XboxImage.NotOutRun2);  // (every disc has default.xbe)
            if(missing.Count>0)return Or2Courses.Missing("This OutRun 2 disc image doesn't have all Scud Race and Daytona files.",missing);
            return needed.All(image.Whole)?null:ExtraTexts.Say(XboxImage.CutOff);
        }
        // Null when `path` is an OutRun 2 disc image with every file this needs, else why not (for the status line).
        internal static string CheckSource(string path) {
            if(String.IsNullOrEmpty(path)||!File.Exists(path))return ExtraTexts.Say("This file can't be found.");
            try{using(var image=new XboxImage(path))return Problem(image);}
            catch(InvalidDataException ex){return ex.Message;}
            catch(IOException ex){return ExtraTexts.Say("This file can't be read. {0}",ex.Message);}
            catch(UnauthorizedAccessException ex){return ExtraTexts.Say("This file can't be read. {0}",ex.Message);}
        }

        // Converts both sets into output\Stage\<code> and output\Scripts. Reads the image, writes only below `output`,
        // and nothing of a stage before all its files are converted and checked. A file that is damaged or not
        // understood is an error in the result; cancelling, and a disk or access error, throws. Two stages at a time:
        // the largest models have 26 MB, and each is in memory a few times over while it is converted.
        internal static Or2ConvertResult ConvertImage(string path,string output,Action<int,string> report,CancellationToken cancel) {
            var result=new Or2ConvertResult();
            using(var image=new XboxImage(path)) {
                string problem=Problem(image);if(problem!=null)throw new InvalidDataException(problem);
                var codes=ExtraSet.ScudRace.Codes.Concat(ExtraSet.Daytona.Codes).ToList();
                int total=codes.Count*StageFiles.Length,done=0;
                Action<string> next=file=>{cancel.ThrowIfCancellationRequested();lock(result){if(report!=null)report(done*100/total,file);done++;}};
                Action<string,Exception> failed=(file,ex)=>{
                    if(ex is OperationCanceledException||ex is IOException||ex is UnauthorizedAccessException)ExceptionDispatchInfo.Capture(ex).Throw();
                    lock(result)result.Errors.Add(new Or2FileError{Path=file,Message=ex is InvalidDataException?ex.Message:ex.GetType().Name+": "+ex.Message});
                };
                foreach(var set in new[]{ExtraSet.ScudRace,ExtraSet.Daytona}) {
                    string file="SCRIPTDATA.BIN";
                    try {
                        byte[] course=Or2XboxRoute.Build(set,image.Read("SCRIPTDATA.BIN"),image.Read("CSCDATA.BIN"),image.Read("default.xbe"));
                        file=set.Script;Write(output,file,course);result.Written.Add(file);
                    }catch(Exception ex){failed(file,ex);}
                }
                try {
                    Parallel.ForEach(codes,new ParallelOptions{CancellationToken=cancel,MaxDegreeOfParallelism=2},code=>{
                        string current=code;
                        try {
                            foreach(var file in ConvertStage(image,code,name=>{current=name;next(name);}))
                                {string rel="Stage/"+code+"/"+file.Key;Write(output,rel,file.Value);lock(result)result.Written.Add(rel);}
                        }catch(Exception ex){failed(current,ex);}
                    });
                }catch(AggregateException ex){ExceptionDispatchInfo.Capture(ex.Flatten().InnerExceptions[0]).Throw();}
            }
            if(report!=null)report(100,"done");
            return result;
        }
        static void Write(string output,string rel,byte[] data) {
            string target=Path.Combine(output,rel.Replace('/',Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(target));File.WriteAllBytes(target,data);
        }

        // The converted files of one stage, packed, by name.
        static Dictionary<string,byte[]> ConvertStage(XboxImage image,string code,Action<string> next) {
            var result=new Dictionary<string,byte[]>();var nodes=new Dictionary<string,int[]>();int sections=-1;
            foreach(var file in StageFiles) {
                string source=file.Source.Replace("#",code);next(source);
                if(!file.Needed&&!image.Has(source))continue;
                byte[] data=Zlib.Unpack(image.Read(source));int[] count;int found=-1;
                switch(file.Kind) {
                    case Kind.Model:data=Or2XboxModel.Convert(data,out count);nodes[file.Target]=count;break;
                    case Kind.Visibility:found=Or2XboxStage.CheckVisibility(data,nodes[file.Target.Replace("_bin.sz","_smt.sz")]);break;
                    case Kind.Collision:data=Or2XboxStage.ConvertCollision(data);found=Or2XboxStage.CheckCollision(data);data=Or2XboxStage.WithSize(data);break;
                    default:data=Or2XboxStage.WithSize(data);break;
                }
                if(found>=0&&sections>=0&&found!=sections)throw new InvalidDataException("the stage's files disagree about the number of course sections");
                if(found>=0)sections=found;
                result[file.Target.Replace("#",Borrowed[code])]=Zlib.Compress(data);
            }
            return result;
        }
    }

    // The stage files next to the models (tools/scud_daytona/stage_data.py).
    internal static class Or2XboxStage {
        const int OldQuad=80,NewQuad=64,Normals=48;
        static InvalidDataException Bad(string text){return new InvalidDataException(text);}
        static uint U32(byte[] b,long at){if(at<0||at+4>b.Length)throw Bad("a record is outside the file");return BitConverter.ToUInt32(b,(int)at);}
        static void Put(byte[] b,int at,uint v){Buffer.BlockCopy(BitConverter.GetBytes(v),0,b,at,4);}
        // The XBLA game has the size in front of the small stage files.
        internal static byte[] WithSize(byte[] data){var result=new byte[data.Length+4];Put(result,0,(uint)data.Length);Buffer.BlockCopy(data,0,result,4,data.Length);return result;}

        // Collision version 0105 (original Xbox) -> 0200. The shades at the corners of a road quad leave its record
        // (four fractions, 80 -> 64 bytes) for a table of four bytes a quad at the end.
        internal static byte[] ConvertCollision(byte[] data) {
            if(data.Length<64||Encoding.ASCII.GetString(data,0,8)!="COLI0105")throw Bad("not a collision file of the original Xbox game");
            long quads=U32(data,8);var at=new long[9];  // grid, cell lists, types, quads, normals, three tables, end
            for(int i=0;i<8;i++)at[i]=U32(data,16+i*4);at[8]=data.Length;
            for(int i=0;i<8;i++)if(at[i]%16!=0||at[i]<64||at[i+1]<at[i]||at[i+1]>data.Length)throw Bad("collision section "+i+" is outside the file");
            if(at[4]-at[3]<quads*OldQuad||at[5]-at[4]<quads*Normals||at[3]-at[2]<quads||at[7]-at[6]<quads*2)throw Bad("collision sections are shorter than their quad count");
            var records=new byte[quads*NewQuad];var shades=new byte[quads*4];
            for(int i=0;i<quads;i++) {
                int from=(int)at[3]+i*OldQuad;Buffer.BlockCopy(data,from,records,i*NewQuad,NewQuad);
                for(int k=0;k<4;k++) {
                    double shade=BitConverter.ToSingle(data,from+NewQuad+k*4);
                    if(!(shade>=0&&shade<=1))throw Bad("collision quad "+i+" has a wrong shade");
                    shades[i*4+k]=(byte)(shade*255);
                }
            }
            using(var result=new MemoryStream()) {
                var head=new byte[64];Encoding.ASCII.GetBytes("COLI0200").CopyTo(head,0);Buffer.BlockCopy(data,8,head,8,8);Encoding.ASCII.GetBytes("NEW COLL FMT").CopyTo(head,52);
                result.Write(head,0,64);
                for(int i=0;i<9;i++) {
                    Put(head,16+i*4,(uint)result.Length);
                    if(i==3)result.Write(records,0,records.Length);else if(i==8)result.Write(shades,0,shades.Length);else result.Write(data,(int)at[i],(int)(at[i+1]-at[i]));
                    while(result.Length%32!=0)result.WriteByte(0);
                }
                result.Position=0;result.Write(head,0,64);return result.ToArray();
            }
        }
        // Follows the tables of a version 0200 file. Returns the number of course sections.
        internal static int CheckCollision(byte[] data) {
            long quads=U32(data,8);var need=new long[]{0,0,quads,quads*NewQuad,quads*Normals,quads,quads*2,0,quads*4};var at=new long[10];
            for(int i=0;i<9;i++)at[i]=U32(data,16+i*4);at[9]=data.Length;
            for(int i=0;i<9;i++)if(at[i]%16!=0||at[i+1]>data.Length||at[i+1]-at[i]<need[i])throw Bad("collision section "+i+" is too short");
            if(quads==0)throw Bad("a collision file without road");
            // A grid cell: low half = first entry in the cell lists, high half = where its sub-cells begin.
            for(long p=at[0];p+2<=at[1];p+=2)if(BitConverter.ToUInt16(data,(int)p)>(at[2]-at[1])/2)throw Bad("a collision grid cell points outside the cell lists");
            int last=0;for(long i=0;i<quads;i++)last=Math.Max(last,BitConverter.ToUInt16(data,(int)(at[6]+i*2)));
            return last+1;
        }

        // Node visibility, the same in both games: per model object a table with one list of node numbers per course
        // section, each ending with -1. nodes: of each object of the model. Returns the number of course sections.
        internal static int CheckVisibility(byte[] data,int[] nodes) {
            const int Body=4;
            if(data.Length<16||U32(data,0)!=data.Length-4)throw Bad("visibility file size does not match its size word");
            long tables=U32(data,Body+8)/4-2L;long length=data.Length-Body;int sections=-1;
            if(tables!=nodes.Length)throw Bad("visibility file has "+tables+" objects, the model "+nodes.Length);
            for(int t=0;t<tables;t++) {
                long start=U32(data,Body+8+t*4),end=t+1<tables?U32(data,Body+12+t*4):length;
                if(end>length||start+4>end)throw Bad("visibility table "+t+" is outside the file");
                long count=U32(data,Body+start)/4;if(start+count*4>end)throw Bad("visibility table "+t+" is too long");
                if(sections<0)sections=(int)count;if(count!=sections)throw Bad("visibility tables have different lengths");
                for(int i=0;i<count;i++)for(long at=start+U32(data,Body+start+i*4);;at+=2) {
                    if(at+2>end)throw Bad("a visibility list has no end");
                    int node=BitConverter.ToInt16(data,(int)(Body+at));if(node==-1)break;
                    if(node<0||node>=nodes[t])throw Bad("a visibility list names node "+node+" of "+nodes[t]);
                }
            }
            return sections;
        }
    }

    // The course file of a set (tools/scud_routes: course_file.py, build_routes.py), in the game's own format:
    //   u32 blocks, u32 links, links x { u32 where, u32 target }, blocks x { u32 name hash, u32 count, u32 offset }, data
    // SCRIPTDATA.BIN of the disc has the same format. All little-endian; offsets count from the start of the file.
    internal sealed class Or2XboxRoute {
        static InvalidDataException Bad(string text){return new InvalidDataException(text);}
        sealed class Block{internal uint Hash;internal int Count;internal byte[] Data;}
        readonly List<Block> blocks=new List<Block>();readonly List<int[]> links=new List<int[]>();  // { block, byte in it, target block }

        // The game finds a block by the hash of its upper-case name.
        static uint Hash(string name){uint v=0;foreach(char c in name.ToUpperInvariant())v=unchecked(v*131+c);return v;}
        int Add(string name,int count,params byte[][] data){blocks.Add(new Block{Hash=Hash(name),Count=count,Data=data.SelectMany(d=>d).ToArray()});return blocks.Count-1;}
        static byte[] Words(params uint[] words){var b=new byte[words.Length*4];Buffer.BlockCopy(words,0,b,0,b.Length);return b;}
        byte[] ToFile() {
            var starts=new uint[blocks.Count];uint at=(uint)(8+8*links.Count+12*blocks.Count);
            for(int k=0;k<starts.Length;k++){starts[k]=at;at+=(uint)blocks[k].Data.Length;}
            var result=new List<byte>(Words((uint)blocks.Count,(uint)links.Count));
            foreach(var link in links)result.AddRange(Words(starts[link[0]]+(uint)link[1],starts[link[2]]));
            foreach(int k in Enumerable.Range(0,starts.Length).OrderBy(k=>blocks[k].Hash))result.AddRange(Words(blocks[k].Hash,(uint)blocks[k].Count,starts[k]));
            foreach(var block in blocks)result.AddRange(block.Data);
            return result.ToArray();
        }

        static uint U32(byte[] b,long at){if(at<0||at+4>b.Length)throw Bad("a record is outside the file");return BitConverter.ToUInt32(b,(int)at);}
        // The words of a named block of SCRIPTDATA.BIN, and its record count.
        static uint[] Script(byte[] file,string name,out int count) {
            uint n=U32(file,0),linked=U32(file,4);long directory=8+8L*linked;
            if(directory+12L*n>file.Length)throw Bad("SCRIPTDATA.BIN is not an OutRun 2 script file");
            for(uint i=0;i<n;i++) {
                if(U32(file,directory+12L*i)!=Hash(name))continue;
                uint start=U32(file,directory+12L*i+8);long end=file.Length;
                for(uint k=0;k<n;k++){uint other=U32(file,directory+12L*k+8);if(other>start&&other<end)end=other;}
                uint records=U32(file,directory+12L*i+4);if(start>end||records>1000)throw Bad(name+" in SCRIPTDATA.BIN can't be read");
                count=(int)records;var words=new uint[(end-start)/4];Buffer.BlockCopy(file,(int)start,words,0,words.Length*4);return words;
            }
            throw Bad(name+" is missing in SCRIPTDATA.BIN");
        }

        // CSCDATA.BIN: { stages at, stages, forks at, forks }, tables of record offsets. Offsets in a record count from it.
        sealed class StageData {
            readonly byte[] file;internal readonly uint[] Stages,Forks;
            internal StageData(byte[] file) {
                this.file=file;uint at=U32(file,0),n=U32(file,4),forksAt=U32(file,8),m=U32(file,12);
                if(at!=16||n==0||n>=200||m==0||m>=200)throw Bad("CSCDATA.BIN is not an OutRun 2 stage file");
                Stages=Enumerable.Range(0,(int)n).Select(i=>U32(file,at+4*i)).ToArray();Forks=Enumerable.Range(0,(int)m).Select(i=>U32(file,forksAt+4L*i)).ToArray();
            }
            internal uint Word(uint record,int word){return U32(file,record+4L*word);}
            // Places and directions, as they are; a damaged one can be no number at all.
            internal uint[] Floats(uint record,int word,int count) {
                var values=Enumerable.Range(word,count).Select(i=>Word(record,i)).ToArray();
                if(values.Any(NoNumber))throw Bad("CSCDATA.BIN has a place that is not a number");return values;
            }
            static bool NoNumber(uint v){return (v&0x7F800000)==0x7F800000;}  // (NaN or infinite)
            // The stage's code in the name of its collision file: "6A" for "coli_CS_6A".
            internal string Code(uint record,string prefix) {
                uint offset=Word(record,3);var name=new StringBuilder();
                if(offset!=0)for(long at=(long)record+offset;at<file.Length&&file[at]!=0&&name.Length<64;at++)name.Append((char)file[at]);
                if(!name.ToString().StartsWith(prefix,StringComparison.Ordinal))throw Bad("CSCDATA.BIN has an unexpected collision name");
                string code=name.ToString().Substring(prefix.Length).Split('_')[0];
                if(code.Length==0||code.Length>4)throw Bad("CSCDATA.BIN has an unexpected collision name");
                return code;
            }
            // { u16 section, u16 lanes, f32 lane width, u32 0 } up to section 0xFFFF -> { u32 section, u32 lanes, f32 width }.
            internal byte[][] Lanes(uint record) {
                var rows=new List<byte[]>();uint offset=Word(record,46);if(offset==0)return new byte[0][];
                for(long at=(long)record+offset;rows.Count<256;at+=12) {
                    uint first=U32(file,at),width=U32(file,at+4);if(NoNumber(width))throw Bad("CSCDATA.BIN has a lane width that is not a number");rows.Add(Words(first&0xFFFF,first>>16,width));
                    if((first&0xFFFF)==0xFFFF)return rows.ToArray();
                }
                throw Bad("a lane table has no end");
            }
            // The largest section number of each stage number.
            internal SortedDictionary<int,int> Lengths() {
                var result=new SortedDictionary<int,int>();
                foreach(uint record in Stages){uint stage=Word(record,0);if(stage>=200)throw Bad("CSCDATA.BIN has a wrong stage number");int n;result.TryGetValue((int)stage,out n);result[(int)stage]=Math.Max(n,(int)(Word(record,48)&0xFFFF));}
                return result;
            }
        }

        // default.xbe has a table of up to 16 section ranges { i16 first, i16 last } per stage number, closed by (-1,-1).
        // Its place isn't fixed, so it is found by its shape: every stage must have ranges, and in three quarters of the
        // rows (a few of the real ones don't) they must fit the stage's length.
        static Dictionary<int,int[][]> FindRanges(byte[] exe,SortedDictionary<int,int> lengths) {
            int first=lengths.Keys.First(),last=lengths.Keys.Last(),size=0x40*(last-first+1);
            Dictionary<int,int[][]> found=null;var tried=new HashSet<int>();
            for(int at=0;at+4<=exe.Length;) {
                if(exe[at]!=0xFF||exe[at+1]!=0xFF||exe[at+2]!=0xFF||exe[at+3]!=0xFF){at++;continue;}
                for(int start=at-0x3C;start<at;start+=4) {
                    if(start<0||start+size>exe.Length||!tried.Add(start))continue;
                    var rows=new Dictionary<int,int[][]>();int good=0;
                    foreach(var stage in lengths) {
                        var row=Row(exe,start+0x40*(stage.Key-first));if(row.Length==0)break;
                        rows.Add(stage.Key,row.Where(r=>Fits(r,stage.Value)).ToArray());if(rows[stage.Key].Length==row.Length)good++;
                    }
                    if(rows.Count<lengths.Count||good*4<lengths.Count*3)continue;
                    if(found!=null)throw Bad("default.xbe has more than one table of course sections");
                    found=rows;
                }
                at+=4;
            }
            if(found==null)throw Bad("default.xbe has no table of course sections");
            return found;
        }
        static bool Fits(int[] range,int length){return range[0]>=0&&range[0]<range[1]&&range[1]<=length;}
        static int[][] Row(byte[] exe,int at) {
            var row=new List<int[]>();
            for(int i=0;i<16;i++) {
                var range=new int[]{BitConverter.ToInt16(exe,at+i*4),BitConverter.ToInt16(exe,at+i*4+2)};
                if(range[0]==-1&&range[1]==-1)return row.ToArray();row.Add(range);
            }
            return new int[0][];
        }

        // Fork ids are only looked up while a course file loads; the game code puts its own definitions there.
        const uint FirstJoin=67;
        // The course file of a set. The stages run one after the other: between two of them lies the borrowed stage's own
        // fork, both sides leading on, and after the last one an OutRun 2 goal.
        internal static byte[] Build(ExtraSet set,byte[] script,byte[] cscdata,byte[] exe) {
            bool scud=set==ExtraSet.ScudRace;int n=set.Codes.Length;
            var ids=scud?new uint[]{1,2,3,4}:new uint[]{5,6,8};             // stage numbers borrowed (src/extra_routes.cpp)
            uint goalSlot=scud?10u:14u,goalFork=scud?10u:13u;                // the ending is picked by goal slot - 10
            int count,unused;string source=scud?"ScudCourse":"DaytonaCourse";
            var rows=Script(script,source,out count);var times=Script(script,scud?"OutrunTimes_SCUD":"OutrunTimes_DAYTONA",out unused);
            if(count!=n||rows.Length!=n*13||times.Length<n)throw Bad(source+" in SCRIPTDATA.BIN is not the course this was made for");
            var stages=new StageData(cscdata);var ranges=FindRanges(exe,stages.Lengths());
            var route=new Or2XboxRoute();string name="csc_data_"+(scud?"scud":"daytona");

            // OutRun 2's records name their exits by record number. The game wants slots of its route pyramid: depth d
            // starts at d * (d + 1) / 2, and a right exit moves one column.
            var slots=new uint[n];var cells=new uint[n];uint column=0;
            for(int i=0;i<n;i++) {
                int left=(int)rows[i*13+6],right=(int)rows[i*13+7];
                if(left!=-1&&left!=i+1||right!=-1&&right!=i+1||(left==right)!=(i==n-1)||i==n-1&&left!=-1)throw Bad(source+" is not one line of stages");
                cells[i]=(uint)(i*(i+1)/2)+column;slots[i]=i<n-1?cells[i]:goalSlot;if(right!=-1)column++;
                if(times[i]==0||times[i]>=600)throw Bad(source+" has a wrong time");
            }
            var course=new byte[n][];var joins=new List<uint>();
            for(int i=0;i<n;i++) {
                uint next=i<n-1?slots[i+1]:0xFFFFFFFF;if(!joins.Contains(rows[i*13+5]))joins.Add(rows[i*13+5]);
                var record=new uint[30];record[1]=slots[i];record[4]=times[i];record[7]=ids[i];record[8]=i<n-1?ids[i]:goalFork;
                record[9]=record[10]=0xFFFFFFFF;record[11]=record[12]=next;record[29]=cells[i]!=slots[i]?cells[i]+1:0;course[i]=Words(record);
            }
            route.Add(name+"_course",n,course);int stageBlock=route.Add(name+"_stages",n),joinBlock=route.Add(name+"_joins",joins.Count);

            var values=new List<byte>();
            for(int i=0;i<n;i++) {
                uint number=rows[i*13+4];if(number>=stages.Stages.Length)throw Bad(source+" names a stage that does not exist");
                uint record=stages.Stages[number],none=stages.Word(record,4),stage=stages.Word(record,0);  // (none: the file number for "no file")
                string code=stages.Code(record,"coli_CS_");if(code!=set.Codes[i])throw Bad(source+" has stage "+code+" where "+set.Codes[i]+" was expected");
                uint sections=stages.Word(record,48)&0xFFFF,turned=stages.Word(record,27);
                var lanes=stages.Lanes(record);var row=ranges[(int)stage];
                if(sections<10||sections>4000||lanes.Length<2||row.Length>15)throw Bad("CSCDATA.BIN has wrong values for stage "+code);  // (as the game checks)
                int laneBlock=route.Add(name+"_lanes_"+code,lanes.Length,lanes);
                int rangeBlock=route.Add(name+"_ranges_"+code,row.Length,row.Select(r=>Words((uint)(r[0]&0xFFFF)|(uint)r[1]<<16)).ToArray());
                int at=values.Count;
                values.AddRange(Words(ids[i],number,Tag(code),sections));values.AddRange(Words(stages.Floats(record,55,6)));
                values.AddRange(Words(stages.Word(record,17),turned<<16|turned>>16,sections*36/100,sections*72/100,0,(uint)lanes.Length,0,(uint)row.Length,
                    stages.Word(record,14)!=none?1u:0u,stages.Word(record,29)!=none?1u:0u));
                route.links.Add(new[]{stageBlock,at+14*4,laneBlock});route.links.Add(new[]{stageBlock,at+16*4,rangeBlock});
            }
            route.blocks[stageBlock].Data=values.ToArray();values.Clear();

            for(int i=0;i<joins.Count;i++) {
                if(joins[i]>=stages.Forks.Length)throw Bad(source+" names a fork that does not exist");
                uint record=stages.Forks[joins[i]];
                bool model=stages.Word(record,1)!=stages.Word(record,14);  // (a goal area has no road model of its own)
                string code=model?stages.Code(record,"coli_BK_"):"";var lanes=model?stages.Lanes(record):new byte[0][];int at=values.Count;
                values.AddRange(Words(FirstJoin+(uint)i,joins[i],Tag(code),stages.Word(record,48)&0xFFFF,model?1u:0u));
                values.AddRange(Words(stages.Floats(record,49,12)));values.AddRange(Words(0,(uint)lanes.Length));
                if(lanes.Length>0)route.links.Add(new[]{joinBlock,at+17*4,route.Add(name+"_lanes_"+code,lanes.Length,lanes)});
            }
            route.blocks[joinBlock].Data=values.ToArray();
            return route.ToFile();
        }
        static uint Tag(string code){var b=new byte[4];Encoding.ASCII.GetBytes(code).CopyTo(b,0);return BitConverter.ToUInt32(b,0);}
    }
}
