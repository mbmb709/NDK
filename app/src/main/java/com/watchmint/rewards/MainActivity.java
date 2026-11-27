package com.watchmint.rewards;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.widget.*;
import com.google.android.gms.ads.*;
import com.google.android.gms.ads.rewarded.*;
import com.google.android.ump.*;
import java.text.DateFormat;
import java.util.Date;
import java.util.Random;
import java.util.concurrent.atomic.AtomicBoolean;

public class MainActivity extends Activity {
    private SharedPreferences prefs;
    private LinearLayout root;
    private TextView balance, status, question, quizStatus;
    private Button watch, privacy, retry;
    private RewardedAd ad;
    private ConsentInformation consent;
    private boolean initialized, ready, loading, showing, consentBusy;
    private final Random random = new Random();
    private int correct;
    private int accent, background;
    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }
    private int c(String s) { return Color.parseColor(s); }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        prefs = getSharedPreferences("watchmint", MODE_PRIVATE);
        consent = UserMessagingPlatform.getConsentInformation(this);
        render();
        requestConsent();
    }
    private boolean active() { return !isFinishing() && !isDestroyed(); }
    private TextView text(String value, int size, int color, boolean bold) {
        TextView t = new TextView(this); t.setText(value); t.setTextSize(size); t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        t.setPadding(0,dp(5),0,dp(5)); return t;
    }
    private Button button(String title, Runnable action) {
        Button b = new Button(this); b.setText(title); b.setAllCaps(false); b.setTextSize(15); b.setMinHeight(dp(48));
        b.setOnClickListener(v -> action.run()); root.addView(b); return b;
    }
    private void render() {
        boolean ocean = prefs.getBoolean("oceanSelected",false);
        accent = c(ocean ? "#145C94" : "#17664D"); background = c(ocean ? "#EDF5FD" : "#F1F8F4");
        ScrollView scroll = new ScrollView(this); scroll.setFillViewport(true); scroll.setBackgroundColor(background);
        root = new LinearLayout(this); root.setOrientation(LinearLayout.VERTICAL); scroll.addView(root);
        root.setPadding(dp(20),dp(22),dp(20),dp(22));
        scroll.setOnApplyWindowInsetsListener((v,insets) -> {
            root.setPadding(dp(20)+insets.getSystemWindowInsetLeft(),dp(22)+insets.getSystemWindowInsetTop(),dp(20)+insets.getSystemWindowInsetRight(),dp(22)+insets.getSystemWindowInsetBottom()); return insets;
        });
        setContentView(scroll); scroll.requestApplyInsets();
        root.addView(text("WATCHMINT",14,accent,true));
        root.addView(text("Rewards",32,c("#152921"),true));
        root.addView(text("TEST BUILD • no real ad revenue",13,accent,true));
        LinearLayout card = new LinearLayout(this); card.setOrientation(LinearLayout.VERTICAL); card.setPadding(dp(18),dp(15),dp(18),dp(15));
        GradientDrawable shape = new GradientDrawable(); shape.setColor(accent); shape.setCornerRadius(dp(18)); card.setBackground(shape);
        card.addView(text("Your balance",14,Color.WHITE,false));
        balance = text("",30,Color.WHITE,true); card.addView(balance); card.addView(text("In-app points only • no cash value",13,Color.WHITE,false)); root.addView(card);
        root.addView(text("Daily brain break",23,c("#152921"),true));
        root.addView(text("Play a quick maths quiz for free. Ads are optional.",15,c("#45594F"),false));
        question = text("",26,accent,true); root.addView(question);
        EditText answer = new EditText(this); answer.setInputType(android.text.InputType.TYPE_CLASS_NUMBER); answer.setHint("Your answer"); root.addView(answer);
        quizStatus = text("",14,accent,false); root.addView(quizStatus);
        button("Check answer", () -> {
            String s = answer.getText().toString().trim(); if (s.isEmpty()) return;
            if (s.equals(String.valueOf(correct))) { quizStatus.setText("Correct! Next question."); answer.setText(""); newQuestion(); }
            else quizStatus.setText("Try again.");
        }); newQuestion();
        root.addView(text("Optional reward",23,c("#152921"),true));
        root.addView(text("Watch one rewarded ad to earn 10 Mint Points. Spend points on an app theme. You can skip the ad and keep playing.",15,c("#45594F"),false));
        watch = button("Watch ad • +10 points",this::confirmAd); watch.setEnabled(false);
        retry = button("Check ad availability",() -> { if (!consent.canRequestAds()) requestConsent(); else startAds(); });
        status = text("Checking ad privacy settings…",14,accent,false); root.addView(status);
        button("Themes",this::themes); button("Reward history",this::history);
        Button payout = button("PayPal withdrawals • unavailable",() -> {}); payout.setEnabled(false);
        root.addView(text("Points cannot be transferred or redeemed for cash, gift cards or other real-world value.",13,c("#45594F"),false));
        privacy = button("Ad privacy choices",this::privacyOptions);
        button("About & privacy",() -> new AlertDialog.Builder(this).setTitle("About WatchMint").setMessage("Quiz and virtual points are stored on this device. Google AdMob provides optional ads and may process data for advertising. Use Ad privacy choices when available. No accounts or cash payments in this test version.").setPositiveButton("OK",null).show());
        updateBalance(); refreshButtons();
        if (ad != null) status.setText("Ad ready."); else if (loading) status.setText("Loading ad…"); else if (ready) status.setText("Check ad availability when you want to watch.");
    }
    private void newQuestion() { int a = random.nextInt(20)+1,b = random.nextInt(20)+1; correct=a+b; question.setText(a+" + "+b+" = ?"); }
    private void updateBalance() { balance.setText(prefs.getLong("points",0)+" Mint Points"); }
    private void record(long delta, String reason) {
        long next = prefs.getLong("points",0)+delta;
        String old = prefs.getString("history", "");
        String row = DateFormat.getDateTimeInstance().format(new Date())+" • "+(delta>0?"+":"")+delta+" • "+reason+"\n";
        String log = row+old; if (log.length()>10000) log=log.substring(0,10000);
        prefs.edit().putLong("points",next).putString("history",log).apply(); updateBalance();
    }
    private void history() { String h=prefs.getString("history",""); new AlertDialog.Builder(this).setTitle("Reward history").setMessage(h.isEmpty()?"No transactions yet.":h).setPositiveButton("Close",null).show(); }
    private void themes() {
        boolean owned=prefs.getBoolean("oceanOwned",false);
        new AlertDialog.Builder(this).setTitle("App themes").setItems(new String[]{"Mint • free",owned?"Ocean • unlocked":"Ocean • 30 points"},(d,i)->{
            if(i==0){prefs.edit().putBoolean("oceanSelected",false).apply();render();return;}
            if(owned){prefs.edit().putBoolean("oceanSelected",true).apply();render();return;}
            if(prefs.getLong("points",0)<30){Toast.makeText(this,"Not enough points",Toast.LENGTH_SHORT).show();return;}
            new AlertDialog.Builder(this).setMessage("Spend 30 points to unlock Ocean?").setNegativeButton("Cancel",null).setPositiveButton("Unlock",(x,y)->{
                if(prefs.getBoolean("oceanOwned",false)||prefs.getLong("points",0)<30)return;
                long next=prefs.getLong("points",0)-30;
                String log=DateFormat.getDateTimeInstance().format(new Date())+" • -30 • Ocean theme\n"+prefs.getString("history","");
                prefs.edit().putLong("points",next).putString("history",log.substring(0,Math.min(log.length(),10000))).putBoolean("oceanOwned",true).putBoolean("oceanSelected",true).apply(); render();
            }).show();
        }).setNegativeButton("Close",null).show();
    }
    private void refreshButtons() {
        watch.setEnabled(ad!=null&&!showing&&!consentBusy&&consent.canRequestAds());
        retry.setEnabled(!consentBusy&&!loading&&!showing&&ad==null);
        privacy.setEnabled(!showing&&!consentBusy&&consent.getPrivacyOptionsRequirementStatus()==ConsentInformation.PrivacyOptionsRequirementStatus.REQUIRED);
    }
    private void requestConsent() {
        if(consentBusy||showing)return; consentBusy=true; refreshButtons();
        consent.requestConsentInfoUpdate(this,new ConsentRequestParameters.Builder().build(),()->{
            if(!active())return;
            UserMessagingPlatform.loadAndShowConsentFormIfRequired(this,error->{ if(!active())return; consentBusy=false; refreshButtons(); if(consent.canRequestAds())startAds();else status.setText("Ads unavailable. You can still play."); });
        },error->{ if(!active())return; consentBusy=false;refreshButtons();if(consent.canRequestAds())startAds();else status.setText("Privacy check failed. Try again later."); });
    }
    private void privacyOptions() {
        if(showing||consentBusy)return; ad=null; consentBusy=true; refreshButtons();
        UserMessagingPlatform.showPrivacyOptionsForm(this,error->{ if(!active())return;consentBusy=false;refreshButtons();if(consent.canRequestAds())startAds();else status.setText("Ads unavailable under current privacy settings."); });
    }
    private void startAds() {
        if(!active()||!consent.canRequestAds()||consentBusy)return;
        if(ready){loadAd();return;} if(initialized)return; initialized=true;
        status.setText("Preparing ads…");
        new Thread(()->MobileAds.initialize(getApplicationContext(),result->runOnUiThread(()->{if(!active())return; ready=true;loadAd();}))).start();
    }
    private void loadAd() {
        if(!active()||!ready||loading||showing||ad!=null||consentBusy||!consent.canRequestAds())return;
        loading=true;status.setText("Loading ad…");refreshButtons();
        RewardedAd.load(this,BuildConfig.REWARDED_ID,new AdRequest.Builder().build(),new RewardedAdLoadCallback(){
            @Override public void onAdLoaded(RewardedAd value){if(!active())return;loading=false;if(!consentBusy&&consent.canRequestAds()){ad=value;status.setText("Ad ready.");}else status.setText("Check ad availability.");refreshButtons();}
            @Override public void onAdFailedToLoad(LoadAdError error){if(!active())return;loading=false;ad=null;status.setText("No ad available. Try again later. ("+error.getCode()+")");refreshButtons();}
        });
    }
    private void confirmAd(){if(ad==null||showing||!consent.canRequestAds())return;new AlertDialog.Builder(this).setTitle("Optional rewarded ad").setMessage("Watch an ad for 10 in-app points. You may decline and continue using the app.").setNegativeButton("Not now",null).setPositiveButton("Watch",(d,w)->showAd()).show();}
    private void showAd(){
        if(!active()||ad==null||showing||consentBusy||!consent.canRequestAds())return;
        RewardedAd current=ad;ad=null;showing=true;refreshButtons(); final AtomicBoolean granted=new AtomicBoolean(false);
        current.setFullScreenContentCallback(new FullScreenContentCallback(){
            @Override public void onAdDismissedFullScreenContent(){showing=false;if(active()){status.setText("Ad closed. Check availability for another ad.");refreshButtons();}}
            @Override public void onAdFailedToShowFullScreenContent(AdError error){showing=false;if(active()){status.setText("Ad could not be shown.");refreshButtons();}}
        });
        current.show(this,reward->{if(granted.compareAndSet(false,true)){record(10,"Rewarded ad");if(active())Toast.makeText(this,"+10 Mint Points",Toast.LENGTH_SHORT).show();}});
    }
}
