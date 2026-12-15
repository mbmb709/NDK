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
   reader.setOnImageAvailableListener(this::read,new Handler(Looper.getMainLooper()));
   display=mp.createVirtualDisplay("CapitaLens",w,h,dm.densityDpi,DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,reader.getSurface(),null,null);
  }catch(Exception e){Toast.makeText(this,"Verifică permisiunile și pornește din nou în mod portret.",1).show();stopSelf();}
  return START_NOT_STICKY;
 }
 int dp(int x){return Math.round(x*density);}
 void overlay(){
  chip=new TextView(this);chip.setText("•••");chip.setTextColor(Color.WHITE);chip.setGravity(17);chip.setTypeface(null,1);chip.setMaxWidth(w*2/3);
  chip.setTextSize(prefs.getBoolean("small",false)?11:15);chip.setPadding(dp(11),dp(6),dp(11),dp(6));
  GradientDrawable d=new GradientDrawable();d.setColor(0xee103831);d.setStroke(dp(1),0xff8bf6c4);d.setCornerRadius(dp(18));chip.setBackground(d);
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
      else{boolean small=!prefs.getBoolean("small",false);chip.setTextSize(small?11:15);prefs.edit().putBoolean("small",small).apply();}
    }return true;
   }
  });wm.addView(chip,p);
 }
 void read(ImageReader r){
  if(closed)return;
  try(Image im=r.acquireLatestImage()){
   long now=SystemClock.elapsedRealtime();
   if(im==null||busy||now-last<380)return;
   last=now;
   Image.Plane plane=im.getPlanes()[0];ByteBuffer bytes=plane.getBuffer();
   int width=w*84/100,height=h*7/100,top=h*prefs.getInt("pos",91)/100-height/2;
   int[] rgb=new int[width*height];
   for(int y=0;y<height;y++){
    int j=(top+y)*plane.getRowStride()+(w-width)/2*plane.getPixelStride();
    for(int x=0;x<width;x++,j+=plane.getPixelStride())rgb[y*width+x]=Color.rgb(bytes.get(j)&255,bytes.get(j+1)&255,bytes.get(j+2)&255);
   }
   // Detect the horizontal white span above the lettering.
   int row=height*28/100*width,l=width/2,u=l;
   while(l>0&&white(rgb[row+l]))l--;
   while(u<width&&white(rgb[row+u]))u++;
   int margin=w/100,dy=height*23/100;
   Bitmap crop;
   if(u-l>w/10 && l>0 && u<width)
    crop=Bitmap.createBitmap(rgb,dy*width+l+margin,width,u-l-2*margin,height-2*dy,Bitmap.Config.ARGB_8888);
   else crop=Bitmap.createBitmap(rgb,width,height,Bitmap.Config.ARGB_8888);
   float scale=Math.min(2f,1400f/crop.getWidth());
   Bitmap input=Bitmap.createScaledBitmap(crop,Math.round(crop.getWidth()*scale),Math.round(crop.getHeight()*scale),true);
   busy=true;
   ocr.process(InputImage.fromBitmap(input,0)).addOnCompleteListener(task->{
    busy=false;if(closed)return;
    String answer=null;
    if(task.isSuccessful()){
     for(Text.TextBlock block:task.getResult().getTextBlocks()){
      answer=cities.get(key(block.getText()));
      if(answer==null)for(Text.Line line:block.getLines()){answer=cities.get(key(line.getText()));if(answer!=null)break;}
      if(answer!=null)break;
     }
    }
    long t=SystemClock.elapsedRealtime();
    if(answer!=null){seen=t;chip.setText(answer);}
    else if(t-seen>950)chip.setText(task.isSuccessful()?"•••":"OCR ?");
   });
  }catch(RuntimeException e){busy=false;chip.setText("…");}
 }
 boolean white(int c){return Color.red(c)>220&&Color.green(c)>220&&Color.blue(c)>220;}
 public void onDestroy(){
  closed=true;if(display!=null)display.release();if(reader!=null)reader.close();if(mp!=null)mp.stop();
  if(ocr!=null)ocr.close();if(chip!=null&&chip.isAttachedToWindow())wm.removeView(chip);
  super.onDestroy();
 }
}
