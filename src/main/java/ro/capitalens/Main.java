package ro.capitalens;
import android.app.*;
import android.content.*;
import android.graphics.drawable.*;
import android.media.projection.*;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import android.widget.*;
public class Main extends Activity {
 LinearLayout box; SharedPreferences prefs;
 int dp(int v){return Math.round(v*getResources().getDisplayMetrics().density);}
 TextView label(String s,int size,int color){
  TextView t=new TextView(this); t.setText(s); t.setTextSize(size);t.setTextColor(color);t.setPadding(0,dp(9),0,dp(9));box.addView(t);return t;
 }
 void action(String s,int bg,View.OnClickListener l){
  TextView t=label(s,16,0xffffffff);t.setGravity(17);t.setMinHeight(dp(52));t.setOnClickListener(l);
  GradientDrawable d=new GradientDrawable();d.setColor(bg);d.setCornerRadius(dp(18));t.setBackground(d);
  ((LinearLayout.LayoutParams)t.getLayoutParams()).topMargin=dp(12);
 }
 public void onCreate(Bundle b){
  super.onCreate(b);prefs=getSharedPreferences("lens",0);
  ScrollView sc=new ScrollView(this);box=new LinearLayout(this);box.setOrientation(1);sc.addView(box);
  sc.setBackgroundColor(0xffeff8f4);box.setPadding(dp(24),dp(50),dp(24),dp(46));setContentView(sc);
  int ink=0xff103831,green=0xff006454;
  label("●   GEOGRAFIE   /   OFFLINE",13,green);
  label("CapitaLens 1.2.1",30,ink).setTypeface(null,1);
  TextView demo=label("Test local • Abuja",18,green);demo.setOnClickListener(v->test(demo));
  label("Ține telefonul vertical. Alege întregul ecran, apoi deschide harta. Trage caseta în locul dorit. Țara apare automat. Atinge pentru a vedea și capitala. Ține apăsat o secundă pentru oprire.",16,ink);
  label("Android transmite ecranul aplicației. Căutăm local eticheta în jurul benzii alese, fără să salvăm imaginile. Oprește citirea înainte să deschizi date private.",14,ink);
  TextView pos=label("",15,green);SeekBar bar=new SeekBar(this);box.addView(bar);bar.setMax(92);
  bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener(){
   public void onProgressChanged(SeekBar s,int i,boolean user){pos.setText("Centrul benzii la "+(i+4)+"% de sus  •  implicit 91%");prefs.edit().putInt("pos",i+4).apply();}
   public void onStartTrackingTouch(SeekBar s){} public void onStopTrackingTouch(SeekBar s){}
  });bar.setProgress(prefs.getInt("pos",91)-4);if(bar.getProgress()==0)pos.setText("Centrul benzii la 4% de sus");
  action("Pornește citirea",green,v->start());
  action("Oprește citirea",ink,v->stopService(new Intent(this,Lens.class)));
 }
 void start(){
  if(!Settings.canDrawOverlays(this)){
   Toast.makeText(this,"Permite afișarea deasupra altor aplicații pentru CapitaLens.",Toast.LENGTH_LONG).show();
   startActivityForResult(new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,android.net.Uri.parse("package:"+getPackageName())),1);
  }else{
   stopService(new Intent(this,Lens.class));
   startActivityForResult(getSystemService(MediaProjectionManager.class).createScreenCaptureIntent(),2);
  }
 }
 protected void onActivityResult(int request,int result,Intent data){
  super.onActivityResult(request,result,data);
  if(request==1 && Settings.canDrawOverlays(this)) start();
  if(request==2 && result==RESULT_OK && data!=null){
   startForegroundService(new Intent(this,Lens.class).putExtra("grant",data));moveTaskToBack(true);
  }
 }
 void test(TextView demo){
  try{
   Label db=new Label(this);
   android.graphics.Bitmap image=Label.example("Abuja");
   com.google.mlkit.vision.text.TextRecognizer engine=com.google.mlkit.vision.text.TextRecognition.getClient(com.google.mlkit.vision.text.latin.TextRecognizerOptions.DEFAULT_OPTIONS);
   demo.setText("Verific citirea…");
   engine.process(com.google.mlkit.vision.common.InputImage.fromBitmap(image,0)).addOnCompleteListener(t->{
    String k=t.isSuccessful()?db.match(t.getResult().getText()):null;
    demo.setText("abuja".equals(k)?"Test reușit • Abuja → "+db.countries.get(k):"Test nereușit • Reîncearcă");engine.close();
   });
  }catch(Exception e){demo.setText("Test indisponibil");}
 }
}
