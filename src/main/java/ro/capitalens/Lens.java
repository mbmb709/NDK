package ro.capitalens;
import android.app.*;
import android.content.*;
import android.graphics.*;
import android.graphics.drawable.GradientDrawable;
import android.hardware.display.*;
import android.media.*;
import android.media.projection.*;
import android.os.*;
import android.util.DisplayMetrics;
import android.view.*;
import android.widget.*;
import java.util.*;
import java.io.*;
import java.nio.ByteBuffer;
import java.text.Normalizer;
import com.google.mlkit.vision.common.InputImage;
import com.google.mlkit.vision.text.*;
import com.google.mlkit.vision.text.latin.TextRecognizerOptions;

public class Lens extends Service {
 MediaProjection mp; VirtualDisplay display; ImageReader reader; TextRecognizer ocr;
 WindowManager wm; WindowManager.LayoutParams p; TextView chip; SharedPreferences prefs;
 Map<String,String> cities=new HashMap<>();
 int w,h; float density; boolean busy,closed; long last,seen;
 public IBinder onBind(Intent i){return null;}
 String key(String s){return Normalizer.normalize(s,Normalizer.Form.NFD).toLowerCase(Locale.ROOT).replaceAll("[^a-z]","");}
 public int onStartCommand(Intent intent,int flags,int id){
  if(intent==null || "stop".equals(intent.getAction())){stopSelf();return START_NOT_STICKY;}
  if(mp!=null)return START_NOT_STICKY;
  try {
   getSystemService(NotificationManager.class).createNotificationChannel(new NotificationChannel("scan","Citire",NotificationManager.IMPORTANCE_LOW));
   PendingIntent stop=PendingIntent.getService(this,0,new Intent(this,Lens.class).setAction("stop"),PendingIntent.FLAG_IMMUTABLE);
   startForeground(12,new Notification.Builder(this,"scan").setSmallIcon(android.R.drawable.ic_menu_view)
    .setContentTitle("CapitaLens citește ecranul").setContentText("Atinge pentru oprire").setContentIntent(stop).setOngoing(true)
    .addAction(android.R.drawable.ic_delete,"Oprește",stop).build());
   Intent grant=intent.getParcelableExtra("grant");
   mp=getSystemService(MediaProjectionManager.class).getMediaProjection(Activity.RESULT_OK,grant);
   mp.registerCallback(new MediaProjection.Callback(){public void onStop(){stopSelf();}},new Handler(Looper.getMainLooper()));
   try(BufferedReader br=new BufferedReader(new InputStreamReader(getAssets().open("cities.txt"),"UTF-8"))){
    String line;
    while((line=br.readLine())!=null){
     String iso=line.substring(0,2);
     String country=new Locale("",iso).getDisplayCountry(new Locale("ro"));
     switch(iso){case "US":country="SUA";break;case "GB":country="Regatul Unit";break;case "XK":country="Kosovo";break;case "PS":country="Palestina";break;case "CD":country="R.D. Congo";break;case "CG":country="Rep. Congo";break;case "AE":country="Emiratele Arabe Unite";break;}
     for(String city:line.substring(3).split("[|]"))cities.put(key(city),country);
    }
   }
   prefs=getSharedPreferences("lens",0);wm=getSystemService(WindowManager.class);
   DisplayMetrics dm=new DisplayMetrics();wm.getDefaultDisplay().getRealMetrics(dm);
   w=dm.widthPixels;h=dm.heightPixels;density=dm.density;
   if(w>h)throw new IllegalStateException();
   overlay();
   ocr=TextRecognition.getClient(TextRecognizerOptions.DEFAULT_OPTIONS);
   reader=ImageReader.newInstance(w,h,PixelFormat.RGBA_8888,3);
   reader.setOnImageAvailableListener(r->schedule(),ui);
   display=mp.createVirtualDisplay("CapitaLens",w,h,dm.densityDpi,DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,reader.getSurface(),null,null);
  }catch(Exception e){Toast.makeText(this,"Verifică permisiunile și pornește din nou în mod portret.",1).show();stopSelf();}
  return START_NOT_STICKY;
 }
 int dp(int x){return Math.round(x*density);}
 void overlay(){
  chip=new TextView(this);chip.setText("·");chip.setTextColor(Color.WHITE);chip.setGravity(17);chip.setTypeface(null,1);chip.setMaxWidth(w*2/3);
  chip.setIncludeFontPadding(false);chip.setShadowLayer(dp(2),0,1,0xda000000);
  chip.setMinWidth(dp(30));chip.setMinHeight(dp(22));chip.setPadding(dp(4),dp(2),dp(4),dp(2));
  style();
  p=new WindowManager.LayoutParams(-2,-2,WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE,PixelFormat.TRANSLUCENT);
  p.gravity=Gravity.TOP|Gravity.LEFT;p.x=prefs.getInt("x",dp(14));p.y=prefs.getInt("y",h/6);
  chip.setOnTouchListener(new View.OnTouchListener(){
   float x,y;int a,b;boolean drag;
   public boolean onTouch(View v,MotionEvent e){
    int dx=(int)(e.getRawX()-x),dy=(int)(e.getRawY()-y);
    switch(e.getActionMasked()){
     case 0:x=e.getRawX();y=e.getRawY();a=p.x;b=p.y;drag=false;break;
     case 2:if(Math.abs(dx)+Math.abs(dy)>dp(4))drag=true;
      if(drag){p.x=Math.max(0,Math.min(w-v.getWidth(),a+dx));p.y=Math.max(0,Math.min(h-v.getHeight(),b+dy));wm.updateViewLayout(v,p);}break;
     case 1:
      if(drag)prefs.edit().putInt("x",p.x).putInt("y",p.y).apply();
      else if(e.getEventTime()-e.getDownTime()>700)stopSelf();
      else{detail=!detail;style();show();}
    }return true;
   }
  });wm.addView(chip,p);
 }
 final Handler ui=new Handler(Looper.getMainLooper());
 boolean detail,pending,queued;
 String result="",info="Se caută…";
 void style(){
  chip.setTextSize(detail?13:10);chip.setTextColor(detail?Color.WHITE:0xc9ffffff);
  GradientDrawable d=new GradientDrawable();d.setColor(detail?0xd0103831:0x350f2630);
  d.setCornerRadius(dp(8));chip.setBackground(d);
 }
 void show(){
  String value=detail?info+(result.isEmpty()?"":" → "+result):(result.isEmpty()?"·":result);
  if(!value.contentEquals(chip.getText()))chip.setText(value);
 }
 // Delay acquisition, never discard the last frame when the screen stops moving.
 void schedule(){
  pending=true;
  if(closed||busy||queued)return;
  queued=true;
  ui.postDelayed(()->{queued=false;pending=false;if(!closed)read();},Math.max(0,last+300-SystemClock.elapsedRealtime()));
 }
 void read(){
  try(Image im=reader.acquireLatestImage()){
   if(im==null)return;
   last=SystemClock.elapsedRealtime();
   Image.Plane plane=im.getPlanes()[0];ByteBuffer bytes=plane.getBuffer();
   int center=h*prefs.getInt("pos",91)/100;
   int top=Math.max(0,center-h/9),bottom=Math.min(h,center+h/9);
   int width=w*94/100,height=bottom-top;
   int[] rgb=new int[width*height];
   int step=plane.getPixelStride(),stride=plane.getRowStride();
   boolean black=true;
   for(int y=0;y<height;y++){
    int j=(top+y)*stride+(w-width)/2*step;
    for(int x=0;x<width;x++,j+=step){
     int c=Color.rgb(bytes.get(j)&255,bytes.get(j+1)&255,bytes.get(j+2)&255);
     rgb[y*width+x]=c;if((c&0xf0f0f0)!=0)black=false;
    }
   }
   if(black){result="";info="Captură neagră";show();return;}
   int target=center-top;
   int start=-1,best=Integer.MAX_VALUE,a=0,b=0;
   // The light interior is vertically continuous even where the letters interrupt it.
   int radius=width/16;
   for(int y=0;y<=height;y++){
    int count=0;
    if(y<height)for(int x=width/2-radius;x<width/2+radius;x++)if(white(rgb[y*width+x]))count++;
    if(count>radius*0.68){if(start<0)start=y;}
    else if(start>=0){
     int len=y-start,dist=Math.abs((start+y)/2-target);
     if(len>w/26 && len<w/5 && dist<best){best=dist;a=start;b=y;}
     start=-1;
    }
   }
   Bitmap clean=null;
   if(b>a){
    int len=b-a,l=width/2,r=l;
    for(int y=a+len/5;y<b-len/5;y+=Math.max(1,len/14)){
     int i=width/2,j=i;
     while(i>0&&white(rgb[y*width+i]))i--;
     while(j<width-1&&white(rgb[y*width+j]))j++;
     if(j-i>r-l){l=i;r=j;}
    }
    int pad=len/7;
    if(r-l>len && r-l>2*pad+32){
     clean=Bitmap.createBitmap(rgb,(a+pad)*width+l+pad,width,r-l-2*pad,len-2*pad,Bitmap.Config.ARGB_8888);
    }
   }
   Bitmap band=Bitmap.createBitmap(rgb,width,height,Bitmap.Config.ARGB_8888);
   scan(clean==null?band:clean,clean==null?null:band,"");
  }catch(RuntimeException e){fail("Captură "+e.getClass().getSimpleName());}
 }
 void fail(String error){busy=false;result="";info=error;show();if(pending)schedule();}
 String lookup(String raw){
  String k=key(raw),exact=cities.get(k);
  if(exact!=null||k.length()<5||k.length()>32)return exact;
  String match=null;
  for(String name:cities.keySet()){
   if(Math.abs(name.length()-k.length())>1||name.length()<5)continue;
   int i=0,j=0,errors=0;
   while(i<k.length()&&j<name.length()){
    if(k.charAt(i)==name.charAt(j)){i++;j++;continue;}
    if(++errors>1)break;
    if(k.length()>=name.length())i++;
    if(k.length()<=name.length())j++;
   }
   if(errors+k.length()-i+name.length()-j<=1){
    String country=cities.get(name);
    if(match!=null&&!match.equals(country))return null;
    match=country;
   }
  }
  return match;
 }
 void scan(Bitmap src,Bitmap fallback,String prior){
  busy=true;
  float scale=fallback==null?Math.min(2f,1700f/src.getWidth()):Math.min(3f,Math.min(160f/src.getHeight(),1900f/src.getWidth()));
  Bitmap input=Bitmap.createScaledBitmap(src,Math.round(src.getWidth()*scale),Math.round(src.getHeight()*scale),true);
  ocr.process(InputImage.fromBitmap(input,0)).addOnCompleteListener(task->{
   if(closed)return;
   if(!task.isSuccessful()){fail("OCR indisponibil");return;}
   String answer=null,raw=task.getResult().getText().trim().replace('\n',' ');
   outer:for(Text.TextBlock block:task.getResult().getTextBlocks()){
    for(Text.Line line:block.getLines()){
     answer=lookup(line.getText());
     if(answer!=null){raw=line.getText();break outer;}
    }
    answer=lookup(block.getText());if(answer!=null)break;
   }
   if(answer==null&&fallback!=null){scan(fallback,null,raw);return;}
   busy=false;
   if(!prior.isEmpty()&&answer==null)raw=prior;
   info=raw.isEmpty()?"Fără text":raw.substring(0,Math.min(32,raw.length()));
   result=answer==null?"":answer;show();if(pending)schedule();
  });
 }
 boolean white(int c){return Color.red(c)>220&&Color.green(c)>220&&Color.blue(c)>220;}
 public void onDestroy(){
  closed=true;ui.removeCallbacksAndMessages(null);if(display!=null)display.release();if(reader!=null)reader.close();if(mp!=null)mp.stop();
  if(ocr!=null)ocr.close();if(chip!=null&&chip.isAttachedToWindow())wm.removeView(chip);
  super.onDestroy();
 }
}
