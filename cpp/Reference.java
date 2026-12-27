import ch.epfl.rechor.journey.*; import ch.epfl.rechor.timetable.*; import ch.epfl.rechor.timetable.mapped.*;
import java.nio.file.*; import java.time.*; import java.util.*; import java.io.*;
public class Reference {
 static long mix(long x){ x^=x>>>30; x*=0xbf58476d1ce4e5b9L; x^=x>>>27; x*=0x94d049bb133111ebL; return x^(x>>>31);}
 public static void main(String[] a) throws Exception {
 TimeTable t=new CachedTimeTable(FileTimeTable.in(Path.of("timetable"))); LocalDate d=LocalDate.of(2025,5,27);
 int n=t.stations().size(); Map<String,Integer> id=new HashMap<>(); for(int i=0;i<n;i++) id.put(t.stations().name(i),i);
 String[] big={"Lausanne","Genève","Zürich HB","Bern","Basel SBB","Lugano","Ecublens VD, EPFL","Chur","Sion","St. Gallen"};
 int[] dst=new int[110]; for(int i=0;i<10;i++) dst[i]=id.get(big[i]); Random g=new Random(7); for(int i=10;i<110;i++) dst[i]=g.nextInt(n);
 Router r=new Router(t); for(int i=0;i<12;i++) r.profile(d,dst[i]);
 int maxc=0; try(PrintWriter w=new PrintWriter("cpp/reference.txt")){ for(int q=0;q<110;q++){ long s=System.nanoTime(); Profile p=r.profile(d,dst[q]); double ms=(System.nanoTime()-s)/1e6;
  long[] h={0,0,0}; for(int st=0;st<n;st++){ final int S=st; p.forStation(st).forEach(c->{ h[0]++; h[1]+=mix(((long)S<<40)|((long)(PackedCriteria.depMins(c)+240)<<20)|((long)(PackedCriteria.arrMins(c)+240)<<7)|PackedCriteria.changes(c)); h[2]=Math.max(h[2],PackedCriteria.changes(c));});}
  maxc=(int)Math.max(maxc,h[2]); w.println(dst[q]+" "+h[0]+" "+Long.toUnsignedString(h[1])+" "+ms); }}
 System.out.println("max changes "+maxc); }}
