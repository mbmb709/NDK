package ro.sunwatch;
import android.app.*;
import android.app.job.*;
import android.os.*;
import android.content.*;
import android.text.InputType;
import android.view.*;
import android.widget.*;
import android.security.keystore.*;
import android.util.Base64;
import java.security.KeyStore;
import javax.crypto.*;
import javax.crypto.spec.GCMParameterSpec;

public class Home extends Activity {
    EditText station,token;
    TextView report;
    SharedPreferences p;
    final Handler timer=new Handler(Looper.getMainLooper());
    final Runnable redraw=new Runnable(){public void run(){report.setText(p.getString("report","Așteaptă prima citire.")+"\n\n"+p.getString("market","")+"\n\n"+p.getString("alerts",""));timer.postDelayed(this,2500);}};
    static SecretKey key() throws Exception {
        KeyStore store=KeyStore.getInstance("AndroidKeyStore"); store.load(null);
        if(store.containsAlias("deye")) return (SecretKey)store.getKey("deye",null);
        KeyGenerator gen=KeyGenerator.getInstance("AES","AndroidKeyStore");
        gen.init(new KeyGenParameterSpec.Builder("deye",3).setBlockModes("GCM").setEncryptionPaddings("NoPadding").build());return gen.generateKey();
    }
    static String secret(String input,boolean encrypt) throws Exception {
        Cipher c=Cipher.getInstance("AES/GCM/NoPadding");
        if(encrypt){c.init(Cipher.ENCRYPT_MODE,key());return Base64.encodeToString(c.getIV(),2)+"."+Base64.encodeToString(c.doFinal(input.getBytes("UTF-8")),2);}
        String[] parts=input.split("\\."); c.init(Cipher.DECRYPT_MODE,key(),new GCMParameterSpec(128,Base64.decode(parts[0],2)));
        return new String(c.doFinal(Base64.decode(parts[1],2)),"UTF-8");
    }
    LinearLayout box;
    TextView label(String s,int size){TextView v=new TextView(this);v.setText(s);v.setTextSize(size);v.setPadding(0,14,0,8);box.addView(v);return v;}
    void button(String text,View.OnClickListener action){Button b=new Button(this);b.setText(text);box.addView(b);b.setOnClickListener(action);}
    public void onCreate(Bundle b){super.onCreate(b);p=getSharedPreferences("solar",0);
        ScrollView scroll=new ScrollView(this);box=new LinearLayout(this);box.setOrientation(1);int pad=(int)(20*getResources().getDisplayMetrics().density);box.setPadding(pad,pad,pad,pad);scroll.addView(box);setContentView(scroll);
        label("Monitor solar",32);label("Producție și alerte pentru minere",18);report=label("",16);
        label("Conectare Deye OpenAPI · Europa",22);station=new EditText(this);station.setHint("ID centrală");station.setInputType(2);station.setText(p.getString("station",""));box.addView(station);
        token=new EditText(this);token.setHint(p.contains("token")?"Token salvat · lasă gol pentru a-l păstra":"Access token Deye OpenAPI");token.setInputType(129);box.addView(token);
        label("Folosește tokenul OpenAPI cu acces la citirea centralei. La expirare, introdu un token nou. Export 0,70 lei/kWh · import 1,60 lei/kWh.",14);
        button("Deschide portalul Deye",v->startActivity(new Intent(Intent.ACTION_VIEW,android.net.Uri.parse("https://developer.deyecloud.com/"))));
        button("Activează și verifică acum",v->startMonitor());button("Oprește monitorizarea",v->{getSystemService(JobScheduler.class).cancelAll();p.edit().putString("market","Monitorizare oprită.").apply();});
    }
    void startMonitor(){try{
        String id=station.getText().toString().trim();Long.parseLong(id);
        String t=token.getText().toString().trim();if(t.isEmpty()&&!p.contains("token"))throw new IllegalArgumentException();
        SharedPreferences.Editor edit=p.edit();
        if(!id.equals(p.getString("station","")))edit.remove("samples").remove("known").remove("alerts").remove("pending").remove("sent").remove("report");
        if(!t.isEmpty())edit.putString("token",secret(t,true));
        edit.putString("station",id).apply();token.setText("");
        if(Build.VERSION.SDK_INT>=33&&checkSelfPermission("android.permission.POST_NOTIFICATIONS")!=0)requestPermissions(new String[]{"android.permission.POST_NOTIFICATIONS"},1);
        ComponentName service=new ComponentName(this,Monitor.class);JobScheduler jobs=getSystemService(JobScheduler.class);
        int periodic=jobs.schedule(new JobInfo.Builder(21,service).setRequiredNetworkType(1).setPersisted(true).setPeriodic(3600000).build());
        int now=jobs.schedule(new JobInfo.Builder(22,service).setRequiredNetworkType(1).setMinimumLatency(0).build());
        Toast.makeText(this,periodic==1&&now==1?"Verificare programată":"Android a refuzat programarea",Toast.LENGTH_LONG).show();
    }catch(Exception e){Toast.makeText(this,"Verifică ID-ul și tokenul.",Toast.LENGTH_LONG).show();}}
    protected void onResume(){super.onResume();redraw.run();}protected void onPause(){timer.removeCallbacks(redraw);super.onPause();}
}
