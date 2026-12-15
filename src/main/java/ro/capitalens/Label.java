package ro.capitalens;
import android.graphics.*;
import java.util.*;
import java.text.Normalizer;
import android.content.Context;
import java.io.*;
final class Label {
 final Map<String,String> countries=new HashMap<>(),names=new HashMap<>();
 Label(Context ctx)throws IOException{
  try(BufferedReader br=new BufferedReader(new InputStreamReader(ctx.getAssets().open("cities.txt"),"UTF-8"))){
   String line;
   while((line=br.readLine())!=null){
    String iso=line.substring(0,2);
    String country=new Locale("",iso).getDisplayCountry(new Locale("ro"));
    switch(iso){case "US":country="SUA";break;case "GB":country="Regatul Unit";break;case "XK":country="Kosovo";break;case "PS":country="Palestina";break;case "CD":country="R.D. Congo";break;case "CG":country="Rep. Congo";break;case "AE":country="Emiratele Arabe Unite";break;}
    String[] aliases=line.substring(3).split("[|]");
    for(String city:aliases){countries.put(key(city),country);names.put(key(city),aliases[0]);}
   }
  }
 }
 static String key(String s){
  return Normalizer.normalize(s,Normalizer.Form.NFD).toLowerCase(Locale.ROOT).replaceAll("[^a-z]","");
 }
 String match(String raw){
  if(raw.matches("(?s).*\\d.*"))return null;
  String k=key(raw);
  if(countries.containsKey(k))return k;
  if(k.length()<6||k.length()>32)return null;
  String found=null;
  for(String name:countries.keySet()){
   if(name.length()!=k.length())continue;
   int errors=0;
   for(int i=0;i<k.length()&&errors<2;i++)if(k.charAt(i)!=name.charAt(i))errors++;
   if(errors==1){if(found!=null)return null;found=name;}
  }
  return found;
 }
 static boolean light(int c){
  return Color.red(c)>200 && Color.green(c)>202 && Color.blue(c)>200 && Math.abs(Color.red(c)-Color.blue(c))<39;
 }
 // Flood-fill the pale capsule, leaving dark letters as holes.
 static Bitmap crop(int[] px,int width,int height,int target){
  boolean[] visited=new boolean[px.length];
  int[] queue=new int[px.length];
  int best=Integer.MAX_VALUE;
  Bitmap result=null;
  for(int sy=0;sy<height;sy+=3)for(int sx=width*4/10;sx<=width*6/10;sx+=Math.max(1,width/30)){
   int seed=sy*width+sx;
   if(visited[seed]||!light(px[seed]))continue;
   int l=sx,r=sx,t=sy,b=sy,n=1;
   queue[0]=seed;visited[seed]=true;
   for(int q=0;q<n;q++){
    int j=queue[q],x=j%width,y=j/width;
    l=Math.min(l,x);r=Math.max(r,x);t=Math.min(t,y);b=Math.max(b,y);
    for(int dir=0;dir<4;dir++){
     if((dir==0&&x==0)||(dir==1&&x==width-1))continue;
     int k=j+(dir==0?-1:dir==1?1:dir==2?-width:width);
     if(k>=0&&k<px.length&&!visited[k]&&light(px[k])){queue[n++]=k;visited[k]=true;}
    }
   }
   int H=b-t+1,W=r-l+1,score=Math.abs(t+b-2*target)+Math.abs(l+r-width);
   if(H<Math.max(22,width/32)||H>width/4||W<H||W>width*.98||n<.48*W*H||score>=best)continue;
   int pad=Math.max(2,H/7),left=l+pad,right=r-pad,top=t+pad,bottom=b-pad;
   int minX=right,maxX=left,minY=bottom,maxY=top,count=0;
   for(int y=top;y<=bottom;y++)for(int x=left;x<=right;x++){
    int c=px[y*width+x];
    if(Color.red(c)+Color.green(c)+Color.blue(c)<345){
     minX=Math.min(minX,x);maxX=Math.max(maxX,x);minY=Math.min(minY,y);maxY=Math.max(maxY,y);count++;
    }
   }
   if(maxY-minY<H*.14||maxX-minX<H*.23||count<H*.55||maxY-minY>H*.68)continue;
   int tw=maxX-minX+1,th=maxY-minY+1;
   float scale=Math.min(4f,Math.min(56f/th,1700f/tw));
   Bitmap letters=Bitmap.createBitmap(px,minY*width+minX,width,tw,th,Bitmap.Config.ARGB_8888);
   int outW=Math.round(tw*scale),outH=Math.round(th*scale);
   result=Bitmap.createBitmap(outW+48,outH+48,Bitmap.Config.ARGB_8888);
   Canvas dest=new Canvas(result);dest.drawColor(Color.WHITE);
   dest.drawBitmap(letters,null,new Rect(24,24,24+outW,24+outH),new Paint(Paint.FILTER_BITMAP_FLAG));
   best=score;
  }
  return result;
 }
 static Bitmap contrast(Bitmap source){
  int w=source.getWidth(),h=source.getHeight();int[] data=new int[w*h];
  source.getPixels(data,0,w,0,0,w,h);
  for(int i=0;i<data.length;i++)data[i]=Color.green(data[i])<145?Color.BLACK:Color.WHITE;
  return Bitmap.createBitmap(data,w,h,Bitmap.Config.ARGB_8888);
 }
 static Bitmap example(String name){
  Bitmap sample=Bitmap.createBitmap(690,250,Bitmap.Config.ARGB_8888);
  Canvas c=new Canvas(sample);c.drawColor(0xffa7d2de);
  Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);p.setTextSize(24);p.setTypeface(Typeface.DEFAULT_BOLD);
  float span=p.measureText(name)/2+26;
  p.setColor(0xff1d334a);c.drawRoundRect(342-span,88,348+span,162,37,37,p);
  p.setColor(0xfff6fafd);c.drawRoundRect(345-span,91,345+span,159,34,34,p);
  p.setColor(Color.BLACK);p.setTextAlign(Paint.Align.CENTER);c.drawText(name,345,133,p);
  int[] data=new int[690*250];sample.getPixels(data,0,690,0,0,690,250);
  return crop(data,690,250,125);
 }
}
