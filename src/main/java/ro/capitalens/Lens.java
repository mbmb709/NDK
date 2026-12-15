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
 Label db;
 int w,h; float density; boolean busy,closed; long last,seen;
 public IBinder onBind(Intent i){return null;}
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
   db=new Label(this);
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
 String current="";
 void style(){
  chip.setTextSize(detail?11:10);
  chip.setTextColor(Color.WHITE);
  chip.setBackgroundColor(Color.TRANSPARENT);
  chip.setAlpha(.57f);
 }
 void show(){
  String value=current.isEmpty()?"·":(detail?db.names.get(current)+" → ":"")+db.countries.get(current);
  if(!value.contentEquals(chip.getText()))chip.setText(value);
 }
 // Delay acquisition, never discard the last frame when the screen stops moving.
 void schedule(){
  pending=true;
  if(closed||busy||queued)return;
  queued=true;
  ui.postDelayed(()->{queued=false;pending=false;if(!closed)read();},Math.max(0,last+240-SystemClock.elapsedRealtime()));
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
   Bitmap label=black?null:Label.crop(rgb,width,height,center-top);
   if(label==null){finishScan(null);return;}
   scan(label,false);
  }catch(RuntimeException e){finishScan(null);}
 }
 void finishScan(String k){
  busy=false;
  if(closed)return;
  current=k==null?"":k;
  show();
  if(pending)schedule();
 }
 void scan(Bitmap src,boolean retry){
  busy=true;
  ocr.process(InputImage.fromBitmap(src,0)).addOnCompleteListener(task->{
   if(closed)return;
   String k=task.isSuccessful()?db.match(task.getResult().getText()):null;
   if(k==null&&!retry){
    try{scan(Label.contrast(src),true);}catch(RuntimeException ex){finishScan(null);}
   }else finishScan(k);
  });
 }
 public void onDestroy(){
  closed=true;ui.removeCallbacksAndMessages(null);if(display!=null)display.release();if(reader!=null)reader.close();if(mp!=null)mp.stop();
  if(ocr!=null)ocr.close();if(chip!=null&&chip.isAttachedToWindow())wm.removeView(chip);
  super.onDestroy();
 }
}
