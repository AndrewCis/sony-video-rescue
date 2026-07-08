param([string]$File)
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Collections.Generic;
public static class Codec {
    static uint U32(byte[] b,long o){return (uint)((b[o]<<24)|(b[o+1]<<16)|(b[o+2]<<8)|b[o+3]);}
    static string F(byte[] b,long o){return ""+(char)b[o]+(char)b[o+1]+(char)b[o+2]+(char)b[o+3];}
    static List<long[]> Find(byte[] b,long s,long e,string n){var r=new List<long[]>();long o=s;while(o+8<=e){long sz=U32(b,o);string nm=F(b,o+4);long h=8;if(sz==1){sz=(long)(((ulong)U32(b,o+8)<<32)|U32(b,o+12));h=16;}if(sz<8||o+sz>e)break;if(nm==n)r.Add(new long[]{o+h,o+sz});o+=sz;}return r;}
    static long[] First(byte[] b,long s,long e,string n){var l=Find(b,s,e,n);return l.Count>0?l[0]:null;}
    public static string Run(string path){
        byte[] b; using(var fs=File.OpenRead(path)){long len=fs.Length;int tail=(int)Math.Min(8L*1024*1024,len);fs.Seek(len-tail,SeekOrigin.Begin);b=new byte[tail];fs.Read(b,0,tail);}
        long ms=-1,me=-1; for(long o=0;o+8<=b.Length;o++){if(F(b,o+4)=="moov"){long sz=U32(b,o);long h=8;if(sz==1){h=16;}if(o+sz<=b.Length){ms=o+h;me=o+sz;break;}}}
        if(ms<0)return "no moov";
        var sb=new System.Text.StringBuilder();
        foreach(var tk in Find(b,ms,me,"trak")){
            var mdia=First(b,tk[0],tk[1],"mdia"); if(mdia==null)continue;
            var hdlr=First(b,mdia[0],mdia[1],"hdlr"); string h=hdlr!=null?F(b,hdlr[0]+8):"?";
            var minf=First(b,mdia[0],mdia[1],"minf"); if(minf==null)continue;
            var stbl=First(b,minf[0],minf[1],"stbl"); if(stbl==null)continue;
            var stsd=First(b,stbl[0],stbl[1],"stsd"); if(stsd==null)continue;
            // stsd content: [4 ver/flags][4 entry_count][entry: 4 size][4 fourcc]
            string codec=F(b,stsd[0]+8+4);
            sb.AppendLine("trak handler="+h+"  codec(stsd)="+codec);
        }
        return sb.ToString();
    }
}
'@
[Codec]::Run($File)
