using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

// Reads single files out of an original Xbox disc image of OutRun 2 or OutRun 2006: Coast 2 Coast, in place: nothing is
// unpacked, and the image is only opened for reading. The disc has an XDVDFS file system.
//   OutRun 2: default.xbe and two CRI volumes, media\data1.cvm and media\data2.cvm. A volume is an ISO 9660 image behind
//   a short header, with all its files in one folder. Read() takes the bare name.
//   Coast 2 Coast: plain folders. Only Stage\<code> is read; Read() takes "Stage/PALM/<name>".
//
// Two kinds of image are known: the file system alone (a repacked "xiso", offset 0), and a full copy of the disc, in
// which it starts at 0x18300000.
//
// Every place and size is checked against the file or volume it lies in. C# 5 (the .NET Framework compiler).
namespace Outrun.Setup {
    internal sealed class XboxImage:IDisposable {
        internal const string NotAnImage="This isn't an Xbox disc image. Choose the image of your own OutRun 2 disc for the original Xbox (an .iso file).";
        internal const string NotOutRun2="This isn't an OutRun 2 disc image. Choose the image of your own OutRun 2 disc for the original Xbox.";
        internal const string NotAC2cImage="This isn't an Xbox disc image. Choose the image of your own Coast 2 Coast disc for the original Xbox (an .iso file), or the folder of the installed PC version.";
        internal const string PlayStationC2c="This is a PlayStation 2 or PSP version, and those don't work. Choose Coast 2 Coast for the original Xbox (an .iso file), or the folder of the PC version.";
        internal const string PlayStationOutRun2="This is a PlayStation 2 or PSP version, and those don't work. Choose OutRun 2 for the original Xbox (an .iso file).";
        internal const string Packed="This file is packed or compressed (such as zip, 7z, rar or chd). Unpack it first, then choose what was in it.";
        internal const string NotC2c="This isn't a Coast 2 Coast disc image. Choose the image of your own Coast 2 Coast disc for the original Xbox, or the folder of the PC version.";
        internal const string C2cInstead="This is a Coast 2 Coast disc image. Choose it above, for the OutRun 2 courses.";
        internal const string OutRun2Instead="This is an OutRun 2 disc image. Choose it below, for Scud Race and Daytona. The OutRun 2 courses need Coast 2 Coast.";
        const int Sector=2048,MaxFolder=1<<20,MaxFile=64<<20;  // (the largest file needed has 4 MB)
        static readonly long[] Partitions={0,0x18300000};
        static readonly string[] Volumes={"data1.cvm","data2.cvm"};
        internal const string CutOff="This disc image is cut off or damaged. Make the image again from your disc.";
        struct Place{public long Offset,Size;public bool Folder;}  // Offset -1: not inside the image

        readonly Stream stream;readonly object gate=new object();
        readonly Dictionary<string,Place> files=new Dictionary<string,Place>(StringComparer.OrdinalIgnoreCase);

        internal XboxImage(string path):this(new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read,65536,FileOptions.RandomAccess)){}
        // Throws InvalidDataException with a text for the player when this isn't an image of the disc wanted.
        internal XboxImage(string path,bool c2c):this(new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read,65536,FileOptions.RandomAccess),c2c){}
        internal XboxImage(Stream image,bool c2c=false) {
            stream=image;
            try {
                byte[] head;long start=Start(out head);
                if(start<0)throw Not(IsPacked()?Packed:IsPlayStation()?(c2c?PlayStationC2c:PlayStationOutRun2):c2c?NotAC2cImage:NotAnImage);
                var disc=new Place{Offset=start,Size=stream.Length-start};
                var root=DiscFolder(disc,U32(head,20),U32(head,24));
                Place media,exe,stages;
                bool isC2c=root.TryGetValue("Stage",out stages)&&stages.Folder;
                if(c2c&&isC2c){ReadStages(disc,start,stages);return;}
                if(isC2c)throw Not(C2cInstead);
                if(c2c)throw Not(root.TryGetValue("media",out media)&&media.Folder&&media.Offset>=0&&DiscFolder(disc,(media.Offset-start)/Sector,media.Size).ContainsKey(Volumes[0])?OutRun2Instead:NotC2c);
                if(!root.TryGetValue("media",out media)||!media.Folder||!root.TryGetValue("default.xbe",out exe)||exe.Folder)throw Not(NotOutRun2);
                files["default.xbe"]=exe;Need(media);
                var folder=DiscFolder(disc,(media.Offset-start)/Sector,media.Size);
                foreach(string name in Volumes) {
                    Place volume;
                    if(!folder.TryGetValue(name,out volume)||volume.Folder)throw Not(NotOutRun2);
                    Need(volume);ReadVolume(volume);
                }
            }catch{stream.Dispose();throw;}
        }
        public void Dispose(){stream.Dispose();}
        internal IEnumerable<string> Names{get{return files.Keys;}}  // as the disc spells them
        internal bool Has(string name){return files.ContainsKey(name);}
        internal bool Whole(string name){return files[name].Offset>=0;}  // (its bytes are all in the image)
        // A whole file: default.xbe, or one from either volume. (Called from several threads.)
        internal byte[] Read(string name) {
            Place file;if(!files.TryGetValue(name,out file))throw new InvalidDataException("not in the disc image");
            Need(file);
            if(file.Size>MaxFile)throw new InvalidDataException("the file is too large");
            return ReadAt(file.Offset,(int)file.Size);
        }

        // Where the disc's file system starts, -1: this is no image of an original Xbox disc.
        long Start(out byte[] head) {
            head=null;
            foreach(long at in Partitions) {
                if(at+0x10000+Sector>stream.Length)continue;
                head=ReadAt(at+0x10000,Sector);
                if(Text(head,0,20)=="MICROSOFT*XBOX*MEDIA"&&Text(head,Sector-20,20)=="MICROSOFT*XBOX*MEDIA")return at;
            }
            return -1;
        }
        // For the launcher: whether `path` is an image of any original Xbox disc.
        XboxImage(Stream image,int any){stream=image;}
        internal static bool IsXboxDisc(string path) {
            try{using(var image=new XboxImage(new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read),0)){byte[] head;return image.Start(out head)>=0;}}
            catch(IOException){return false;}catch(UnauthorizedAccessException){return false;}
        }
        // Files players pick by mistake, for a better answer than "not an Xbox disc image". Archives and compressed disc
        // images by their first bytes (CISO: Xbox and PSP, CCIM: Xbox).
        bool IsPacked() {
            if(stream.Length<8)return false;
            string first=Latin(ReadAt(0,8),0,8);
            return new[]{"PK\x03\x04","7z\xBC\xAF\x27\x1C","Rar!","CISO","ZISO","CCIM","MComprHD"}.Any(m=>first.StartsWith(m,StringComparison.Ordinal));
        }
        // A PlayStation 2 or PSP disc is ISO 9660: its descriptor names the system, or its root folder has SYSTEM.CNF or
        // PSP_GAME. The descriptor is also looked for in a CD image with whole sectors of 2352 bytes (.bin).
        bool IsPlayStation() {
            foreach(long at in new long[]{16*Sector,16*2352+16,16*2352+24}) {
                if(at+Sector>stream.Length)continue;
                byte[] data=ReadAt(at,Sector);if(data[0]!=1||Text(data,1,5)!="CD001")continue;
                string system=Text(data,8,32).Trim();if(system=="PLAYSTATION"||system=="PSP GAME")return true;
                long folder=(long)U32(data,158)*Sector,size=Math.Min(U32(data,166),65536);
                if(at!=16*Sector||folder+size>stream.Length)continue;
                data=ReadAt(folder,(int)size);
                for(int p=0;p+34<=data.Length;) {
                    int length=data[p],name=data[p+32];
                    if(length==0){p=(p/Sector+1)*Sector;continue;}  // (a record never crosses a sector)
                    if(p+33+name>data.Length)break;
                    string file=Text(data,p+33,name).Split(';')[0];
                    if(file=="SYSTEM.CNF"||file=="PSP_GAME")return true;
                    p+=length;
                }
            }
            return false;
        }

        byte[] ReadAt(long offset,int count) {
            var data=new byte[count];
            lock(gate) {
                stream.Position=offset;
                for(int done=0;done<count;){int n=stream.Read(data,done,count-done);if(n<=0)throw new EndOfStreamException(ExtraTexts.Say("The disc image can't be read to its end."));done+=n;}
            }
            return data;
        }
        static uint U32(byte[] b,int at){return BitConverter.ToUInt32(b,at);}
        static string Text(byte[] b,int at,int count){return Encoding.ASCII.GetString(b,at,count);}
        static string Latin(byte[] b,int at,int count){return new String(b.Skip(at).Take(count).Select(x=>(char)x).ToArray());}
        // `size` bytes from `sector` of the file system in `inside`.
        static Place At(Place inside,long sector,long size,bool folder) {
            bool outside=sector*Sector>inside.Size||size>inside.Size-sector*Sector;
            return new Place{Offset=outside?-1:inside.Offset+sector*Sector,Size=size,Folder=folder};
        }
        static void Need(Place place){if(place.Offset<0)throw Not(CutOff);}
        static InvalidDataException Damaged(){return Not("This disc image is damaged: a folder in it can't be read. Make the image again from your disc.");}
        static InvalidDataException Not(string text){return new InvalidDataException(ExtraTexts.Say(text));}  // (one of the texts for the player)

        // An XDVDFS folder is a binary tree of { u16 left, u16 right, u32 sector, u32 size, u8 attributes, u8 length, name };
        // left and right count in 4-byte words from the start of the folder, 0 = none.
        Dictionary<string,Place> DiscFolder(Place disc,long sector,long size) {
            var result=new Dictionary<string,Place>(StringComparer.OrdinalIgnoreCase);
            if(size==0)return result;
            if(size>MaxFolder)throw Damaged();
            var place=At(disc,sector,size,true);Need(place);var data=ReadAt(place.Offset,(int)size);
            var open=new Stack<int>();var seen=new HashSet<int>();open.Push(0);
            while(open.Count>0) {
                int at=open.Pop();if(!seen.Add(at))continue;
                if(at*4+14>data.Length)throw Damaged();
                int p=at*4,left=BitConverter.ToUInt16(data,p),right=BitConverter.ToUInt16(data,p+2),length=data[p+13];
                if(left==0xFFFF)continue;  // (padding: an empty folder)
                if(p+14+length>data.Length)throw Damaged();
                result[Text(data,p+14,length)]=At(disc,U32(data,p+4),U32(data,p+8),(data[p+12]&0x10)!=0);
                if(left!=0)open.Push(left);if(right!=0)open.Push(right);
            }
            return result;
        }

        // Adds the files of the folders in Coast 2 Coast's Stage folder.
        void ReadStages(Place disc,long start,Place stages) {
            Need(stages);
            foreach(var stage in DiscFolder(disc,(stages.Offset-start)/Sector,stages.Size)) {
                if(!stage.Value.Folder)continue;Need(stage.Value);
                foreach(var file in DiscFolder(disc,(stage.Value.Offset-start)/Sector,stage.Value.Size))if(!file.Value.Folder)files["Stage/"+stage.Key+"/"+file.Key]=file.Value;
            }
        }
        // Adds the files of a CRI volume. The ISO 9660 image in it starts where its volume descriptor (sector 16) says.
        void ReadVolume(Place volume) {
            long descriptor=-1;byte[] data=null;
            for(long at=0;at<0x40000&&at+Sector<=volume.Size;at+=Sector) {
                data=ReadAt(volume.Offset+at,Sector);
                if(data[0]==1&&Text(data,1,5)=="CD001"){descriptor=at;break;}
            }
            // (Other games have volumes of these names too; an encrypted one has no readable descriptor.)
            if(descriptor<16*Sector)throw Not(NotOutRun2);
            long start=descriptor-16*Sector;
            var iso=new Place{Offset=volume.Offset+start,Size=volume.Size-start};
            uint size=U32(data,156+10);if(size>MaxFolder)throw Damaged();
            var folder=At(iso,U32(data,156+2),size,true);Need(folder);data=ReadAt(folder.Offset,(int)size);
            for(int p=0;p<data.Length;) {
                int record=data[p];
                if(record==0){p=(p/Sector+1)*Sector;continue;}  // (records don't cross a sector)
                if(record<34||p+record>data.Length||33+data[p+32]>record)throw Damaged();
                if((data[p+25]&2)==0) {
                    string name=Text(data,p+33,data[p+32]);int version=name.IndexOf(';');if(version>=0)name=name.Substring(0,version);
                    if(!files.ContainsKey(name))files.Add(name,At(iso,U32(data,p+2),U32(data,p+10),false));
                }
                p+=record;
            }
        }
    }
}
