package ro.sunwatch;
import android.app.*;
import android.app.job.*;
import android.content.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.regex.*;
import org.jsoup.*;
import org.jsoup.nodes.*;
import org.jsoup.select.*;
import org.json.*;

public class Monitor extends Service {
    private final ScheduledExecutorService queue=Executors.newSingleThreadScheduledExecutor();
    private ScheduledFuture<?> timer;
    SharedPreferences p;
    @Override public android.os.IBinder onBind(Intent intent){return null;}
    @Override public int onStartCommand(Intent intent,int flags,int startId){
        p=getSharedPreferences("solar",0);
        if(intent!=null && "STOP".equals(intent.getAction())){
            p.edit().putBoolean("enabled",false).putString("market","Monitorizare oprită.").apply();
            stopSelf();return START_NOT_STICKY;
        }
        NotificationManager manager=getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel("monitor","Monitorizare la 1 minut",NotificationManager.IMPORTANCE_LOW));
        int pi=PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT;
        PendingIntent open=PendingIntent.getActivity(this,0,new Intent(this,Home.class),pi);
        PendingIntent stop=PendingIntent.getService(this,1,new Intent(this,Monitor.class).setAction("STOP"),pi);
        startForeground(23,new Notification.Builder(this,"monitor").setSmallIcon(android.R.drawable.ic_popup_sync)
            .setContentTitle("Monitor Deye activ").setContentText("Verificări la aproximativ 1 minut")
            .setContentIntent(open).setOngoing(true).addAction(android.R.drawable.ic_delete,"Oprește",stop).build());
        if(!p.getBoolean("enabled",false)){stopSelf();return START_NOT_STICKY;}
        if(timer==null) timer=queue.scheduleAtFixedRate(this::check,0,60,TimeUnit.SECONDS);
        return START_STICKY;
    }
    @Override public void onDestroy(){
        if(timer!=null)timer.cancel(true);
        queue.shutdownNow();stopForeground(STOP_FOREGROUND_REMOVE);super.onDestroy();
    }
    String fmt(double v){return Double.isFinite(v)?String.format(Locale.US,"%.2f",v):"—";}
    String date(long t){return new java.text.SimpleDateFormat("dd.MM.yyyy HH:mm",Locale.getDefault()).format(new Date(t));}
    boolean notifyUser(String id,String title,String body){
        NotificationManager m=getSystemService(NotificationManager.class);
        m.createNotificationChannel(new NotificationChannel("alerts","Alerte monitor",NotificationManager.IMPORTANCE_DEFAULT));
        if(!m.areNotificationsEnabled()||m.getNotificationChannel("alerts").getImportance()==0)return false;
        PendingIntent open=PendingIntent.getActivity(this,0,new Intent(this,Home.class),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        m.notify(id,1,new Notification.Builder(this,"alerts").setSmallIcon(android.R.drawable.ic_dialog_info).setContentTitle(title).setContentText(body).setStyle(new Notification.BigTextStyle().bigText(body)).setContentIntent(open).setAutoCancel(true).build());return true;
    }
    void check(){
        long now=System.currentTimeMillis();String stage="Deye";
        try{
            String station=p.getString("station","");
            Connection.Response resp=Jsoup.connect("https://eu1-developer.deyecloud.com/v1.0/station/latest").ignoreContentType(true).ignoreHttpErrors(true).followRedirects(false).timeout(18000)
                .header("Authorization","Bearer "+Home.secret(p.getString("token",""),false)).header("Content-Type","application/json")
                .requestBody(new JSONObject().put("stationId",Long.parseLong(station)).toString()).method(Connection.Method.POST).execute();
            JSONObject data=resp.body().trim().startsWith("{")?new JSONObject(resp.body()):new JSONObject();
            if(resp.statusCode()==401||resp.statusCode()==403||data.optString("msg").toLowerCase(Locale.ROOT).matches(".*(token|unauthori|expired).*")){
                if(!p.getBoolean("authIssue",false)&&notifyUser("login","Reconectare Deye","Deschide Monitor solar și actualizează tokenul."))p.edit().putBoolean("authIssue",true).apply();
                throw new Exception("reconectare necesară");}
            if(resp.statusCode()!=200||!data.optBoolean("success"))throw new Exception("răspuns API "+resp.statusCode()+" · "+data.optString("code","indisponibil"));
            long time=data.getLong("lastUpdateTime");if(time<100000000000L)time*=1000;
            double pv=data.optDouble("generationPower"), load=data.optDouble("consumptionPower"),soc=data.optDouble("batterySOC"),bat=data.optDouble("batteryPower");
            double imported=data.optDouble("purchasePower"), exported=data.optDouble("gridPower"), wire=data.optDouble("wirePower");
            if(!Double.isFinite(exported)&&Double.isFinite(wire))exported=Math.max(0,-wire);
            if(!Double.isFinite(imported)&&Double.isFinite(wire))imported=Math.max(0,wire);
            double available=Math.min(exported,Math.min(pv-load+Math.min(0,bat),exported-Math.max(0,bat)));
            if((Double.isFinite(imported)&&imported>30)||(Double.isFinite(wire)&&exported>30&&wire>30))available=0;
            boolean fresh=time<=now+60000&&now-time<=900000;
            String report="Verificat la "+date(now)+"\nDate Deye: "+date(time)+(fresh?"":" · citire veche")+"\nPanouri "+fmt(pv/1000)+" kW  ·  Casă "+fmt(load/1000)+" kW\nBaterie "+fmt(soc)+"%  ·  "+(bat<=0?"încărcare ":"descărcare ")+fmt(Math.abs(bat)/1000)+" kW\nExport "+fmt(exported/1000)+" kW  ·  Import "+fmt(imported/1000)+" kW";
            JSONArray old=new JSONArray(p.getString("samples","[]")),samples=new JSONArray();long newest=0,surplusAt=0;double peak=0;
            for(int i=0;i<old.length();i++){JSONObject x=old.getJSONObject(i);long t=x.getLong("t");if(now-t>7L*86400000)continue;samples.put(x);newest=Math.max(t,newest);if(x.optDouble("w",0)>peak){peak=x.getDouble("w");surplusAt=t;}}
            if(fresh&&time>newest){JSONObject x=new JSONObject().put("t",time).put("report",report);if(Double.isFinite(available)){x.put("w",Math.max(0,available));if(available>peak){peak=available;surplusAt=time;}}samples.put(x);}
            p.edit().putString("samples",samples.toString()).putString("report",report).putBoolean("authIssue",false).apply();
            stage="Piață"; market(now,peak,surplusAt);
        }catch(Exception e){p.edit().putString("market",date(now)+" · "+stage+" · "+e.getClass().getSimpleName()+" · "+(e.getMessage()==null?"verificare nereușită":e.getMessage().replaceAll("(?i)bearer\\s+\\S+","[privat]"))).apply();}
    }
    double number(String text){Matcher m=Pattern.compile("[-+]?\\d[\\d,]*(?:\\.\\d+)?").matcher(text);return m.find()?Double.parseDouble(m.group().replace(",","")):Double.NaN;}
    String normalized(String s){return s.toLowerCase(Locale.ROOT).replaceAll("[^a-z0-9]+"," ").trim();}
    double usdRate() throws Exception {
        try {
            Document rates=Jsoup.connect("https://www.bnr.ro/nbrfxrates.xml").timeout(15000).parser(org.jsoup.parser.Parser.xmlParser()).get();
            Element rate=rates.selectFirst("Rate[currency=USD]"), cube=rates.selectFirst("Cube[date]");
            if(rate==null||cube==null)throw new Exception("BNR incomplet");
            double fx=Double.parseDouble(rate.text());
            if(!Double.isFinite(fx)||fx<=0||java.time.LocalDate.parse(cube.attr("date")).isBefore(java.time.LocalDate.now().minusDays(7)))throw new Exception("BNR invalid");
            return fx;
        }catch(Exception e){
            JSONObject data=new JSONObject(Jsoup.connect("https://api.frankfurter.dev/v1/latest?base=USD&symbols=RON").ignoreContentType(true).timeout(15000).execute().body());
            double fx=data.getJSONObject("rates").getDouble("RON");
            if(!Double.isFinite(fx)||fx<=0||java.time.LocalDate.parse(data.getString("date")).isBefore(java.time.LocalDate.now().minusDays(7)))throw new Exception("Curs USD indisponibil");
            return fx;
        }
    }
    void market(long now,double peak,long sampleTime)throws Exception{
        double fx=usdRate();
        String source="https://www.coinwarz.com/miners"; Document cw=Jsoup.connect(source).timeout(18000).get();
        String body=cw.text();Matcher tariff=Pattern.compile("Electricity\\s*\\$\\s*([0-9.]+)\\s*/\\s*kWh",Pattern.CASE_INSENSITIVE).matcher(body);
        if(!tariff.find())throw new Exception("tariful sursei nu poate fi verificat");
        double sourceRate=Double.parseDouble(tariff.group(1));
        Document av=Jsoup.connect("https://www.asicminervalue.com/miners").timeout(18000).get();
        if(av.select("table tr").size()<2)throw new Exception("catalogul ASIC Miner Value indisponibil");
        JSONObject previous=new JSONObject(p.getString("known","{}")),next=new JSONObject(previous.toString()),pending=new JSONObject(p.getString("pending","{}")),sent=new JSONObject(p.getString("sent","{}"));
        boolean baseline=!p.contains("known");int count=0;StringBuilder listed=new StringBuilder();
        for(Element row:cw.select("tr")){
            Elements cells=row.select("td");if(cells.size()<9)continue;
            Element link=cells.get(1).selectFirst("a[href]");if(link==null)continue;
            String model=link.text(),id=link.absUrl("href");if(id.isEmpty()||model.isEmpty())continue;
            double w=number(cells.get(5).text()),daily=number(cells.get(7).text().replace("-$","$-"));
            if(!Double.isFinite(w)||w<=0||!Double.isFinite(daily))continue;
            double hourly=(daily/24+sourceRate*w/1000)*fx, margin=hourly-.70*w/1000, grid=hourly-1.60*w/1000;
            boolean eligible=margin>0&&w<=peak;
            count++;next.put(id,eligible);
            if(baseline||!eligible||previous.optBoolean(id)||sent.has(id))continue;
            String core=normalized(model).replaceFirst("^(bitmain |goldshell |jasminer )","").replaceFirst("^(antminer )","");
            String[] words=core.split(" ");if(words.length==0||words[0].length()<2)continue;
            Element matched=null;
            for(Element a:av.select("table tr")){String n=normalized(a.text());if(!(" "+n+" ").contains(" "+words[0]+" "))continue;
                String kw=String.valueOf((int)w);if(!a.text().replace(",","").matches("(?is).*\\b"+kw+"\\s*W\\b.*"))continue;
                matched=a;break;}
            if(matched==null){next.put(id,false);continue;}
            String offer=matched.text();String buy=cells.last().text();
            String msg=model+" · "+cells.get(2).text()+" · "+fmt(w/1000)+" kW\nVenit "+fmt(hourly)+" lei/h · peste export +"+fmt(margin)+" lei/h · din rețea "+fmt(grid)+" lei/h.\nSurplus observat "+fmt(peak/1000)+" kW la "+date(sampleTime)+".\nOferta "+buy+" · "+(offer.toLowerCase(Locale.ROOT).contains("pre-order")||core.contains("z1 max")?"precomandă":"stoc de verificat")+".\nEstimare operațională la "+date(now)+", înainte de amortizare.\n"+id+"\nhttps://www.asicminervalue.com/miners";
            pending.put(id,msg);
        }
        if(count==0)throw new Exception("catalogul CoinWarz nu a putut fi citit");
        p.edit().putString("known",next.toString()).putString("pending",pending.toString()).commit();
        Iterator<String> keys=pending.keys();while(keys.hasNext()){String id=keys.next();if(!next.optBoolean(id))continue;String msg=pending.getString(id);if(!sent.has(id)&&notifyUser(id,"Miner profitabil",msg)){sent.put(id,true);listed.append(msg).append("\n\n");keys.remove();}}
        String history=listed.toString()+p.getString("alerts","");
        p.edit().putString("sent",sent.toString()).putString("pending",pending.toString()).putString("alerts",history.substring(0,Math.min(history.length(),14000))).putString("market",date(now)+" · "+count+" modele verificate\nSurplus maxim observat în ultimele 7 zile: "+fmt(peak/1000)+" kW").commit();
    }
}
