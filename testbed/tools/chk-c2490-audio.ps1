Add-Type -TypeDefinition @'
using System; using System.IO; using System.Text;
public static class ChkAud {
  static void Stat(byte[] b, int g, out double maB, out double rBE, out double maL, out double rLE, out double zp){
    long saBE=0,sdBE=0,saLE=0,sdLE=0,z=0,n=0; int pB=0,pL=0; bool f=true;
    for(int i=0;i+1<g;i+=2){ if(b[i]==0&&b[i+1]==0)z++; int sB=(short)((b[i]<<8)|b[i+1]); int sL=(short)((b[i+1]<<8)|b[i]); saBE+=sB<0?-sB:sB; saLE+=sL<0?-sL:sL; if(!f){int dB=sB-pB;sdBE+=dB<0?-dB:dB;int dL=sL-pL;sdLE+=dL<0?-dL:dL;} pB=sB;pL=sL;f=false;n++; }
    maB=(double)saBE/n; rBE=maB>0?(double)sdBE/(n-1)/maB:9; maL=(double)saLE/n; rLE=maL>0?(double)sdLE/(n-1)/maL:9; zp=100.0*z/n;
  }
  public static string Run(string path, long[] offs, int sz){
    var sb=new StringBuilder();
    using(var fs=File.OpenRead(path)){
      foreach(long o in offs){
        byte[] b=new byte[sz]; fs.Seek(o,SeekOrigin.Begin); int g=fs.Read(b,0,sz);
        double maB,rBE,maL,rLE,zp; Stat(b,g,out maB,out rBE,out maL,out rLE,out zp);
        string verdict = zp>90?"CEROS/silencio":(maB<300?"casi-silencio":(rBE<0.92?"PCM be AUDIBLE":(rLE<0.92?"PCM le AUDIBLE":"no-PCM/video")));
        sb.AppendLine(string.Format("@{0,10}: be(|s|{1,6:F0} r{2:F2}) le(|s|{3,6:F0} r{4:F2}) z{5,3:F0}% => {6}", o, maB, rBE, maL, rLE, zp, verdict));
      }
    }
    return sb.ToString();
  }
}
'@
$offs = @([long]8308120, [long]14935075, [long]21898978, [long]28637939, [long]35466313)
Write-Output "=== C2490 audio en offsets reales del moov (chunk size 192192):"
[ChkAud]::Run("C:\work\untrunc-master\testbed\original\C2490.MP4", $offs, 192192)
