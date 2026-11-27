package com.riftshift.survival;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.SharedPreferences;
import android.graphics.*;
import android.os.Bundle;
import android.view.*;
import com.google.android.gms.ads.*;
import com.google.android.gms.ads.rewarded.*;
import com.google.android.ump.*;
import java.util.*;
import java.util.concurrent.atomic.AtomicBoolean;

public class MainActivity extends Activity {
    Arena game;
    ConsentInformation consent;
    RewardedAd rewarded;
    boolean initialized, sdkReady, loading, showing, consentBusy;
    @Override public void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().getDecorView().setSystemUiVisibility(5894);
        consent=UserMessagingPlatform.getConsentInformation(this);
        game=new Arena(); setContentView(game);
        requestConsent();
    }
    @Override protected void onPause(){super.onPause();if(game!=null)game.pauseGame();}
    @Override protected void onResume(){super.onResume();getWindow().getDecorView().setSystemUiVisibility(5894);if(game!=null){game.last=0;game.invalidate();}}
    @Override protected void onDestroy(){if(game!=null&&game.tones!=null)game.tones.release();super.onDestroy();}
    @Override public void onBackPressed(){if(game!=null)game.back();else super.onBackPressed();}
    boolean alive(){return !isDestroyed()&&!isFinishing();}
    void requestConsent(){
        if(consentBusy||showing)return; consentBusy=true;
        consent.requestConsentInfoUpdate(this,new ConsentRequestParameters.Builder().build(),()->{
            if(!alive())return;
            UserMessagingPlatform.loadAndShowConsentFormIfRequired(this,e->{consentBusy=false;if(alive()&&consent.canRequestAds())startAds();});
        },e->{consentBusy=false;if(alive()&&consent.canRequestAds())startAds();});
    }
    void privacy(){
        if(showing||consentBusy)return;
        if(consent.getPrivacyOptionsRequirementStatus()!=ConsentInformation.PrivacyOptionsRequirementStatus.REQUIRED){
            new AlertDialog.Builder(this).setTitle("Ad privacy").setMessage("No additional ad privacy form is currently required. You can play without watching any ads.").setPositiveButton("OK",null).show();return;
        }
        rewarded=null;consentBusy=true;
        UserMessagingPlatform.showPrivacyOptionsForm(this,e->{consentBusy=false;if(alive()&&consent.canRequestAds())startAds();});
    }
    void startAds(){
        if(!alive()||consentBusy||!consent.canRequestAds())return;
        if(sdkReady){loadAd();return;}if(initialized)return;initialized=true;
        new Thread(()->MobileAds.initialize(getApplicationContext(),x->runOnUiThread(()->{if(!alive())return;sdkReady=true;loadAd();}))).start();
    }
    void loadAd(){
        if(!alive()||!sdkReady||loading||rewarded!=null||showing||consentBusy||!consent.canRequestAds())return;
        loading=true;
        RewardedAd.load(this,BuildConfig.REWARDED_ID,new AdRequest.Builder().build(),new RewardedAdLoadCallback(){
            @Override public void onAdLoaded(RewardedAd a){loading=false;if(alive()&&!consentBusy&&consent.canRequestAds())rewarded=a;game.invalidate();}
            @Override public void onAdFailedToLoad(LoadAdError e){loading=false;rewarded=null;game.invalidate();}
        });
    }
    void offerDouble(){
        if(game.state!=4||game.doubled||game.runReward<=0||showing)return;
        if(rewarded==null||consentBusy||!consent.canRequestAds()){if(!consent.canRequestAds())requestConsent();else startAds();game.notice("Ad not ready. Try later.");return;}
        new AlertDialog.Builder(this).setTitle("Double your credits?").setMessage("Watch an optional ad to earn "+game.runReward+" bonus credits. Your original reward is already saved.").setNegativeButton("No thanks",null).setPositiveButton("Watch ad",(d,w)->showDouble()).show();
    }
    void showDouble(){
        if(!alive()||game.state!=4||game.doubled||rewarded==null||showing||consentBusy||!consent.canRequestAds())return;
        RewardedAd a=rewarded;rewarded=null;showing=true;final int amount=game.runReward; final AtomicBoolean paid=new AtomicBoolean();
        a.setFullScreenContentCallback(new FullScreenContentCallback(){
            @Override public void onAdDismissedFullScreenContent(){showing=false;game.invalidate();loadAd();}
            @Override public void onAdFailedToShowFullScreenContent(AdError e){showing=false;game.notice("Ad unavailable.");loadAd();}
        });
        a.show(this,r->{if(paid.compareAndSet(false,true)){game.doubled=true;game.addCredits(amount);game.notice("BONUS +"+amount);}});
    }
    class Arena extends View {
        final int BG=Color.rgb(7,11,25), CY=Color.rgb(66,235,255), MG=Color.rgb(255,79,149), GOLD=Color.rgb(255,209,103), WHITE=Color.rgb(235,245,255), MUTED=Color.rgb(144,167,196), PANEL=Color.rgb(18,28,51);
        final SharedPreferences save=getSharedPreferences("rift",MODE_PRIVATE);
        final Random random=new Random();
        final Paint p=new Paint(3);
        final ArrayList<Enemy> enemies=new ArrayList<>();
        final ArrayList<Shot> shots=new ArrayList<>(), hostile=new ArrayList<>();
        final ArrayList<Spark> sparks=new ArrayList<>();
        final float[] stars=new float[100];
        final String[] names={"PULSE","TRIDENT","RAIL"};
        final String[] details={"Balanced rapid fire","Three-way spread","Piercing heavy bolts"};
        final String[] upgradeNames={"HULL","DAMAGE","FIRE RATE","THRUST"};
        final String[] upgradeDetails={"Maximum health","Damage per shot","Faster firing","Movement response"};
        final int[] levels=new int[4];
        int state=0,credits,best,weapon,owned,skin,skins,shopTab=0,phase=0,health,maxHealth,energy,score,wave,kills,spawned,quota,combo,runReward,moveId=-1;
        boolean doubled, bossSpawned;
        final int[] mods=new int[8], choices=new int[3];
        final String[] modNames={"OVERDRIVE","TWIN ECHO","ORBIT DRONE","VAMP CORE","PHASE BATTERY","REPAIR KIT","SHOCKWAVE","GLASS CANNON"};
        final String[] modInfo={"+22% firing speed","Extra side projectiles","Autonomous support fire","Heal every 12 kills","More energy per absorption","Restore 2 hull + max hull","Stronger NOVA blast","+35% damage, -1 max hull"};
        final ArrayList<Pickup> drops=new ArrayList<>();
        int absorbed,runBonus,streakBest,mission,bestWave,completedRuns,contractDone;
        float dashCd,dashFx,droneFire,shield,shiftFx,shake;
        long lastDashTap;
        final int TEAL=Color.rgb(99,255,180), VIOLET=Color.rgb(168,124,255);
        final android.media.ToneGenerator tones=createTones();
        android.media.ToneGenerator createTones(){try{return new android.media.ToneGenerator(android.media.AudioManager.STREAM_MUSIC,35);}catch(Exception e){return null;}}
        void beep(int tone,int ms){if(tones!=null&&save.getBoolean("sound",true))try{tones.startTone(tone,ms);}catch(Exception ignored){}}
        class Pickup {float x,y,life=8;int kind;Pickup(float a,float b,int k){x=a;y=b;kind=k;}}
        void dash(){if(dashCd>0){notice("DASH recharging");return;}dashCd=4;dashFx=.32f;invul=Math.max(invul,.65f);float dx=tx-x,dy=ty-y;float length=(float)Math.sqrt(dx*dx+dy*dy);if(length<10){dx=0;dy=-1;length=1;}burst(x,y,TEAL,22);x=clamp(x+dx/length*105,25,455);y=clamp(y+dy/length*105,105,700);tx=x;ty=y;burst(x,y,TEAL,22);beep(android.media.ToneGenerator.TONE_PROP_BEEP,65);}
        void chooseMods(){state=5;moveId=-1;ArrayList<Integer> pool=new ArrayList<>();for(int i=0;i<8;i++)if(mods[i]<3&&(i!=7||maxHealth>2))pool.add(i);Collections.shuffle(pool,random);for(int i=0;i<3;i++)choices[i]=i<pool.size()?pool.get(i):5;beep(android.media.ToneGenerator.TONE_PROP_ACK,90);}
        void pickMod(int index){int m=choices[index];mods[m]++;if(m==5){maxHealth++;health=Math.min(maxHealth,health+2);}if(m==7){maxHealth=Math.max(1,maxHealth-1);health=Math.min(health,maxHealth);}state=2;last=0;notice(modNames[m]+" installed");invalidate();}
        void draft(Canvas c){rect(c,0,0,480,800,0,Color.argb(243,7,11,25));text(c,"RIFT MUTATION",240,115,34,VIOLET,true);text(c,"CHOOSE ONE RUN MODIFIER",240,150,18,WHITE,true);text(c,"Build a different ship every run",240,180,16,MUTED,true);for(int i=0;i<3;i++){int m=choices[i],top=215+i*156;rect(c,24,top,456,top+134,14,PANEL);text(c,"0"+(i+1),44,top+30,17,VIOLET,false);text(c,modNames[m],240,top+52,26,WHITE,true);text(c,modInfo[m],240,top+84,18,TEAL,true);text(c,"INSTALL  •  LV "+(mods[m]+1),240,top+115,15,GOLD,true);}}
        void contract(Canvas c){text(c,"PILOT CONTRACTS",240,100,30,WHITE,true);text(c,"Persistent flight record",240,133,17,MUTED,true);String[] a={"Highest wave: "+bestWave,"Completed runs: "+completedRuns,"Contracts completed: "+contractDone};for(int i=0;i<a.length;i++){rect(c,26,175+i*95,454,248+i*95,13,PANEL);text(c,a[i],240,219+i*95,21,WHITE,true);}text(c,"A new contract is issued each run.",240,510,18,TEAL,true);button(c,save.getBoolean("sound",true)?"SOUND: ON":"SOUND: OFF",30,595,450,655,CY,true);button(c,"BACK",30,737,450,785,WHITE,true);}
        String missionText(){return mission==0?"Destroy 25 drones":mission==1?"Absorb 12 bullets":"Reach wave 5";}
        int missionProgress(){return mission==0?kills:mission==1?absorbed:wave;}
        int missionTarget(){return mission==0?25:mission==1?12:5;}
        void checkMission(){if(runBonus==0&&missionProgress()>=missionTarget()){runBonus=40;contractDone++;persist();notice("CONTRACT COMPLETE +40 CR");beep(android.media.ToneGenerator.TONE_PROP_ACK,110);}}

        float x=240,y=600,tx=240,ty=600,scale=1,ox,oy,fire,spawn,elapsed,invul,flash,comboTime,toastTime,transition;
        String message="";
        long last;
        Arena(){super(MainActivity.this);setFocusable(true);credits=save.getInt("credits",0);best=save.getInt("best",0);weapon=save.getInt("weapon",0);owned=save.getInt("owned",1);skin=save.getInt("skin",0);skins=save.getInt("skins",1);
            bestWave=save.getInt("bestWave",0);completedRuns=save.getInt("runs",0);contractDone=save.getInt("contracts",0);for(int i=0;i<4;i++)levels[i]=save.getInt("up"+i,0);
            for(int i=0;i<stars.length;i++)stars[i]=random.nextFloat();}
        void persist(){SharedPreferences.Editor e=save.edit().putInt("credits",credits).putInt("best",best).putInt("weapon",weapon).putInt("owned",owned).putInt("skin",skin).putInt("skins",skins).putInt("bestWave",bestWave).putInt("runs",completedRuns).putInt("contracts",contractDone);for(int i=0;i<4;i++)e.putInt("up"+i,levels[i]);e.apply();}
        void addCredits(int n){credits=Math.max(0,credits+n);persist();}
        void notice(String text){message=text;toastTime=2.8f;invalidate();}
        void start(){Arrays.fill(mods,0);drops.clear();absorbed=runBonus=streakBest=0;mission=random.nextInt(3);dashCd=dashFx=droneFire=shield=shiftFx=shake=0;enemies.clear();shots.clear();hostile.clear();sparks.clear();state=2;wave=1;score=kills=energy=combo=runReward=0;phase=0;doubled=false;elapsed=fire=spawn=invul=flash=comboTime=0;maxHealth=5+levels[0];health=maxHealth;x=tx=240;y=ty=600;moveId=-1;nextWave();last=0;invalidate();}
        void nextWave(){spawned=0;quota=wave%5==0?1:6+wave*2;bossSpawned=false;spawn=.5f;transition=1.4f;}
        void pauseGame(){if(state==2){state=3;moveId=-1;}last=0;invalidate();}
        void back(){if(showing)return;if(state==2)pauseGame();else if(state==3){state=2;last=0;invalidate();}else if(state==5){notice("Choose a mutation to continue");}else if(state!=0){state=0;invalidate();}else finish();}
        void die(){if(state!=2)return;state=4;moveId=-1;runReward=8+kills*3+(wave-1)*10+runBonus;best=Math.max(best,score);bestWave=Math.max(bestWave,wave);completedRuns++;addCredits(runReward);if(rewarded==null)startAds();}
        int phaseColor(int q){return q==0?CY:MG;}
        float clamp(float v,float lo,float hi){return Math.max(lo,Math.min(v,hi));}
        float distance(float a,float b,float c,float d){return (a-c)*(a-c)+(b-d)*(b-d);}
        void damage(){if(invul>0||state!=2)return;if(shield>0){shield=0;invul=.55f;burst(x,y,TEAL,18);return;}health--;shake=.25f;beep(android.media.ToneGenerator.TONE_PROP_NACK,80);invul=1.05f;combo=0;burst(x,y,MG,15);if(health<=0)die();}
        void kill(Enemy e){kills++;combo++;streakBest=Math.max(streakBest,combo);comboTime=3;if(mods[3]>0&&kills%Math.max(4,12-mods[3]*2)==0)health=Math.min(maxHealth,health+1);if(random.nextFloat()<.14f||e.type==3)drops.add(new Pickup(e.x,e.y,random.nextInt(3)));checkMission();score+=e.type==3?500:50+10*Math.min(combo,15);burst(e.x,e.y,phaseColor(e.phase),e.type==3?45:12);}
        void pulse(){if(energy<100){notice("Charge NOVA to 100%");return;}energy=0;flash=.38f;shake=.28f;beep(android.media.ToneGenerator.TONE_PROP_ACK,120);hostile.clear();for(int i=enemies.size()-1;i>=0;i--){Enemy e=enemies.get(i);e.hp-=8+levels[1]*2+mods[6]*6;if(e.hp<=0){kill(e);enemies.remove(i);}}}
        void burst(float a,float b,int col,int n){for(int i=0;i<n;i++){float t=random.nextFloat()*6.283f;float speed=40+random.nextFloat()*170;sparks.add(new Spark(a,b,(float)Math.cos(t)*speed,(float)Math.sin(t)*speed,col));}}
        void spawnEnemy(){
            int type=wave%5==0?3:random.nextInt(wave>=4?4:wave>=2?3:2);if(type==3&&wave%5!=0)type=4;float a=type==3?240:35+random.nextFloat()*410;
            Enemy e=new Enemy(a,-45,type,random.nextInt(2),wave);enemies.add(e);spawned++;
        }
        void playerFire(){float dmg=(1+levels[1]*.35f)*(1+mods[7]*.35f);int color=phaseColor(phase);
            if(weapon==1){for(int i=-1;i<=1;i++)shots.add(new Shot(x+i*8,y-20,i*135,-650,dmg*.72f,phase,color,0));}
            else if(weapon==2)shots.add(new Shot(x,y-20,0,-900,dmg*2.5f,phase,color,2));
            else shots.add(new Shot(x,y-20,0,-720,dmg,phase,color,0));if(mods[1]>0){shots.add(new Shot(x-14,y-10,-85,-650,dmg*.55f*mods[1],phase,color,0));shots.add(new Shot(x+14,y-10,85,-650,dmg*.55f*mods[1],phase,color,0));}
        }
        void enemyFire(Enemy e){
            float angle=(float)Math.atan2(y-e.y,x-e.x);int count=e.type==3?(e.hp<e.maxHp*.5f?11:7):e.type==2?3:e.type==4?5:1;float vel=e.type==3?175:150+wave*4;
            for(int i=0;i<count;i++){float a=angle+(i-(count-1)*.5f)*.23f;int q=e.type==3||e.type==4?(e.phase+i)%2:e.phase;
                hostile.add(new Shot(e.x,e.y,(float)Math.cos(a)*vel,(float)Math.sin(a)*vel,1,q,phaseColor(q),0));}
        }
        void tick(float dt){
            toastTime=Math.max(0,toastTime-dt);if(state!=2)return;
            elapsed+=dt;dashCd=Math.max(0,dashCd-dt);dashFx=Math.max(0,dashFx-dt);shiftFx=Math.max(0,shiftFx-dt);shake=Math.max(0,shake-dt);shield=Math.max(0,shield-dt);droneFire-=dt;if(mods[2]>0&&droneFire<=0){droneFire=.48f;for(int k=0;k<mods[2];k++){float angle=elapsed*3+k*2.094f;float a=x+(float)Math.cos(angle)*38,b=y+(float)Math.sin(angle)*38;shots.add(new Shot(a,b,0,-760,.8f+levels[1]*.2f,phase,TEAL,0));}}transition=Math.max(0,transition-dt);flash=Math.max(0,flash-dt);invul=Math.max(0,invul-dt);comboTime-=dt;if(comboTime<=0)combo=0;
            float f=Math.min(1,dt*(8+levels[3]*1.6f));x+=(tx-x)*f;y+=(ty-y)*f;
            fire-=dt;if(fire<=0){playerFire();float base=weapon==2?.55f:weapon==1?.29f:.20f;fire=base/(1+levels[2]*.16f+mods[0]*.22f);}
            spawn-=dt;if(spawn<=0&&spawned<quota){spawnEnemy();spawn=Math.max(.28f,.85f-wave*.025f);}
            for(int i=enemies.size()-1;i>=0;i--){Enemy e=enemies.get(i);e.t+=dt;e.cool-=dt;
                if(e.type==3){e.y=Math.min(150,e.y+75*dt);e.x=240+(float)Math.sin(e.t*.8f)*145;}
                else if(e.type==1){e.y+=dt*(65+wave*3);e.x=clamp(e.baseX+(float)Math.sin(e.t*2.2f)*65,25,455);}
                else if(e.type==2){e.y+=dt*(44+wave*2);e.x+=clamp(x-e.x,-90,90)*dt*.5f;}
                else if(e.type==4){e.y=Math.min(240,e.y+95*dt);e.x=clamp(e.baseX+(float)Math.sin(e.t*3)*100,25,455);if(e.t>8)e.y+=dt*600;if(e.t>12){enemies.remove(i);continue;}}else{e.y+=dt*(100+wave*4);}
                if(e.cool<=0&&e.y>30){enemyFire(e);e.cool=Math.max(.55f,(e.type==3?.95f:2.4f)-wave*.04f);}
                if(distance(x,y,e.x,e.y)<(e.radius+15)*(e.radius+15)){damage();if(e.type!=3){enemies.remove(i);continue;}}
                if(e.y>705){enemies.remove(i);continue;}
            }
            for(int i=shots.size()-1;i>=0;i--){Shot s=shots.get(i);s.x+=s.vx*dt;s.y+=s.vy*dt;if(s.y<0||s.x<0||s.x>480){shots.remove(i);continue;}
                boolean remove=false;
                for(int j=enemies.size()-1;j>=0;j--){Enemy e=enemies.get(j);if(s.hit.contains(e))continue;if(distance(s.x,s.y,e.x,e.y)<(e.radius+6)*(e.radius+6)){
                    s.hit.add(e);e.hp-=s.dmg*(e.phase==s.phase?.85f:1.35f);burst(s.x,s.y,s.color,3);
                    if(e.hp<=0){kill(e);enemies.remove(j);}if(s.pierce--<=0){remove=true;break;}}}
                if(remove)shots.remove(i);
            }
            for(int i=hostile.size()-1;i>=0;i--){Shot s=hostile.get(i);s.x+=s.vx*dt;s.y+=s.vy*dt;if(s.y>720||s.y<-20||s.x<-20||s.x>500){hostile.remove(i);continue;}
                if(distance(s.x,s.y,x,y)<19*19){hostile.remove(i);if(s.phase==phase){absorbed++;energy=Math.min(100,energy+20+mods[4]*7);score+=10;checkMission();burst(x,y,s.color,6);}else damage();}}
            for(int i=sparks.size()-1;i>=0;i--){Spark s=sparks.get(i);s.life-=dt;s.x+=s.vx*dt;s.y+=s.vy*dt;if(s.life<=0)sparks.remove(i);}
            for(int i=drops.size()-1;i>=0;i--){Pickup d=drops.get(i);d.life-=dt;d.y+=dt*25;if(distance(x,y,d.x,d.y)<65*65){d.x+=(x-d.x)*dt*8;d.y+=(y-d.y)*dt*8;}if(distance(x,y,d.x,d.y)<24*24){if(d.kind==0)health=Math.min(maxHealth,health+1);else if(d.kind==1)energy=Math.min(100,energy+35);else shield=12;burst(d.x,d.y,TEAL,12);drops.remove(i);}else if(d.life<=0||d.y>720)drops.remove(i);}if(state==2&&spawned>=quota&&enemies.isEmpty()){wave++;hostile.clear();checkMission();if(wave%5==1&&health<maxHealth)health++;nextWave();if(wave%2==0)chooseMods();}
        }
        @Override protected void onDraw(Canvas c){super.onDraw(c);long now=System.nanoTime();float dt=last==0?0:Math.min(.04f,(now-last)/1e9f);last=now;tick(dt);
            scale=Math.min(getWidth()/480f,getHeight()/800f);if(scale<=0)return;ox=(getWidth()-480*scale)/2;oy=(getHeight()-800*scale)/2;c.drawColor(BG);c.save();c.translate(ox,oy);c.scale(scale,scale);c.clipRect(0,0,480,800);background(c);
            if(state==0)menu(c);else if(state==1)shop(c);else if(state==2||state==3){battle(c);if(state==3)paused(c);}else if(state==4)gameOver(c);else if(state==5){battle(c);draft(c);}else if(state==6)contract(c);
            if(toastTime>0){rect(c,24,689,456,728,12,Color.rgb(30,47,76));text(c,message,240,714,17,WHITE,true);}
            c.restore();if(state==2||toastTime>0)postInvalidateOnAnimation();
        }
        void background(Canvas c){p.setShader(new RadialGradient(240,350,540,new int[]{Color.rgb(22,20,58),BG},null,Shader.TileMode.CLAMP));c.drawRect(0,0,480,800,p);p.setShader(null);for(int i=0;i<50;i++){float a=stars[i*2]*480,b=(stars[i*2+1]*800+elapsed*(10+i%4*7))%800;p.setColor(i%5==0?Color.rgb(70,112,160):Color.rgb(28,48,75));c.drawCircle(a,b,i%5==0?1.8f:1,p);}
            p.setColor(Color.rgb(17,29,50));p.setStrokeWidth(1);for(int i=0;i<480;i+=40)c.drawLine(i,0,i,800,p);for(int i=0;i<800;i+=40)c.drawLine(0,i,480,i,p);
        }
        void rect(Canvas c,float l,float t,float r,float b,float radius,int color){p.setColor(color);p.setStyle(Paint.Style.FILL);c.drawRoundRect(l,t,r,b,radius,radius,p);}
        void text(Canvas c,String s,float a,float b,float size,int color,boolean center){p.setColor(color);p.setTextSize(size);p.setTypeface(Typeface.create("sans-serif-condensed",Typeface.BOLD));p.setTextAlign(center?Paint.Align.CENTER:Paint.Align.LEFT);c.drawText(s,a,b,p);}
        void button(Canvas c,String s,float l,float t,float r,float b,int color,boolean enabled){rect(c,l,t,r,b,11,enabled?PANEL:Color.rgb(15,20,31));p.setColor(enabled?color:Color.rgb(54,66,82));p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(1.5f);c.drawRoundRect(l,t,r,b,11,11,p);p.setStyle(Paint.Style.FILL);text(c,s,(l+r)/2,(t+b)/2+6,18,enabled?color:MUTED,true);}
        void ship(Canvas c,float a,float b,float size,int col,int variant){p.setColor(col);Path q=new Path();q.moveTo(a,b-size);q.lineTo(a+size*.85f,b+size*.72f);q.lineTo(a,b+size*.30f);q.lineTo(a-size*.85f,b+size*.72f);q.close();c.drawPath(q,p);p.setColor(variant==1?GOLD:variant==2?MG:WHITE);c.drawCircle(a,b,size*.21f,p);}
        void menu(Canvas c){text(c,"R I F T / / S H I F T",240,116,39,WHITE,true);text(c,"N E O N   S U R V I V A L",240,149,18,CY,true);
            ship(c,240,269,77,CY,skin);p.setColor(MG);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(2);c.drawCircle(240,269,102,p);p.setStyle(Paint.Style.FILL);
            text(c,"CREDITS  "+credits,240,392,22,GOLD,true);text(c,"BEST SCORE  "+best,240,423,18,MUTED,true);
            button(c,"START RUN",48,455,432,520,CY,true);button(c,"HANGAR / UPGRADES",48,535,432,596,GOLD,true);button(c,"CONTRACTS",48,611,432,665,WHITE,true);button(c,"HOW TO PLAY",48,680,234,723,MUTED,true);button(c,"AD PRIVACY",246,680,432,723,MUTED,true);text(c,BuildConfig.DEBUG ? "v0.2  •  test ads  •  offline gameplay" : "v0.2  •  offline gameplay",240,772,14,MUTED,true);
        }
        int upgradeCost(int i){return 35+levels[i]*30+levels[i]*levels[i]*12;}
        int weaponCost(int i){return i==1?160:280;}
        int skinCost(int i){return i==1?100:180;}
        void shop(Canvas c){text(c,"HANGAR",24,55,32,WHITE,false);text(c,""+credits+" CR",453,54,20,GOLD,true);
            button(c,"UPGRADES",12,80,159,130,CY,shopTab==0);button(c,"WEAPONS",167,80,313,130,CY,shopTab==1);button(c,"SKINS",321,80,468,130,CY,shopTab==2);
            int count=shopTab==0?4:3;for(int i=0;i<count;i++){int top=155+i*125;rect(c,20,top,460,top+112,13,PANEL);
                String title,sub,action;boolean enabled;int cost;
                if(shopTab==0){title=upgradeNames[i]+"  LV "+levels[i]+"/5";sub=upgradeDetails[i];cost=upgradeCost(i);action=levels[i]>=5?"MAX":"BUY "+cost;enabled=levels[i]<5&&credits>=cost;}
                else if(shopTab==1){title=names[i];sub=details[i];cost=weaponCost(i);boolean got=(owned&(1<<i))!=0;action=weapon==i?"EQUIPPED":got?"EQUIP":"BUY "+cost;enabled=weapon!=i&&(got||credits>=cost);}
                else{title=new String[]{"ORIGINAL","SOLAR","VOID"}[i];sub="Cosmetic ship core";cost=skinCost(i);boolean got=(skins&(1<<i))!=0;action=skin==i?"EQUIPPED":got?"EQUIP":"BUY "+cost;enabled=skin!=i&&(got||credits>=cost);}
                text(c,title,34,top+30,21,WHITE,false);text(c,sub,34,top+55,15,MUTED,false);button(c,action,265,top+66,443,top+104,GOLD,enabled);}
            button(c,"BACK",24,737,456,785,CY,true);
        }
        void buy(int i){if(shopTab==0){if(i>=4)return;int cost=upgradeCost(i);if(levels[i]>=5||credits<cost)return;credits-=cost;levels[i]++;}
            else if(i<3){if(shopTab==1){if((owned&(1<<i))==0){int cost=weaponCost(i);if(credits<cost)return;credits-=cost;owned|=1<<i;}weapon=i;}
            else{if((skins&(1<<i))==0){int cost=skinCost(i);if(credits<cost)return;credits-=cost;skins|=1<<i;}skin=i;}}persist();invalidate();}
        void battle(Canvas c){rect(c,0,0,480,85,0,BG);text(c,"WAVE "+wave,18,29,20,WHITE,false);text(c,"SCORE "+score,240,29,20,GOLD,true);button(c,"II",405,9,469,50,WHITE,true);
            for(int i=0;i<maxHealth;i++)rect(c,18+i*18,48,31+i*18,62,3,i<health?MG:Color.rgb(50,35,54));text(c,"NOVA "+energy+"%",338,65,17,CY,true);rect(c,18,75,462,80,2,PANEL);rect(c,18,75,18+444*energy/100f,80,2,CY);
            c.save();if(shake>0)c.translate((float)Math.sin(elapsed*85)*shake*10,(float)Math.cos(elapsed*75)*shake*9);for(Shot s:shots){p.setColor(s.color);p.setStrokeWidth(s.pierce>0?6:3);c.drawLine(s.x,s.y,s.x-s.vx*.025f,s.y-s.vy*.025f,p);}
            for(Shot s:hostile){p.setColor(s.color);c.drawCircle(s.x,s.y,6,p);p.setColor(WHITE);c.drawCircle(s.x,s.y,2,p);}
            for(Enemy e:enemies){int col=phaseColor(e.phase);p.setColor(PANEL);c.drawCircle(e.x,e.y,e.radius,p);p.setColor(col);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(3);c.drawCircle(e.x,e.y,e.radius,p);p.setStyle(Paint.Style.FILL);text(c,e.type==3?"CORE":e.type==4?"S":e.type==2?"X":e.type==1?"V":"O",e.x,e.y+6,e.type==3?22:14,col,true);
                rect(c,e.x-e.radius,e.y-e.radius-9,e.x+e.radius,e.y-e.radius-5,1,PANEL);rect(c,e.x-e.radius,e.y-e.radius-9,e.x-e.radius+e.radius*2*clamp(e.hp/e.maxHp,0,1),e.y-e.radius-5,1,col);}
            for(Spark s:sparks){p.setColor(s.color);p.setAlpha((int)(255*clamp(s.life/.6f,0,1)));c.drawCircle(s.x,s.y,2.5f,p);p.setAlpha(255);}
            for(Pickup d:drops){p.setColor(d.kind==0?TEAL:d.kind==1?GOLD:VIOLET);c.drawCircle(d.x,d.y,10,p);text(c,d.kind==0?"+":d.kind==1?"E":"S",d.x,d.y+5,15,BG,true);}for(int k=0;k<mods[2];k++){float a=elapsed*3+k*2.094f;ship(c,x+(float)Math.cos(a)*38,y+(float)Math.sin(a)*38,9,TEAL,0);}if(shield>0||dashFx>0){p.setColor(TEAL);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(3);c.drawCircle(x,y,34,p);p.setStyle(Paint.Style.FILL);}if(invul<=0||((int)(invul*12)%2==0)){ship(c,x,y,22,phaseColor(phase),skin);p.setColor(phaseColor(phase));p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(1);c.drawCircle(x,y,26,p);p.setStyle(Paint.Style.FILL);}
            if(flash>0){p.setColor(Color.argb((int)(flash*240),80,230,255));c.drawRect(0,85,480,720,p);}
            c.restore();text(c,missionText()+"  "+Math.min(missionProgress(),missionTarget())+"/"+missionTarget(),240,101,14,runBonus>0?TEAL:MUTED,true);if(transition>0)text(c,wave%5==0?"RIFT CORE INCOMING":"WAVE "+wave,240,300,30,wave%5==0?MG:WHITE,true);
            if(combo>1)text(c,"x"+combo+" COMBO",240,115,18,GOLD,true);
            rect(c,0,725,480,800,0,BG);button(c,phase==0?"CYAN SHIFT":"PINK SHIFT",10,735,160,789,phaseColor(phase),true);button(c,dashCd>0?"DASH "+(int)Math.ceil(dashCd):"DASH",170,735,310,789,TEAL,dashCd<=0);button(c,"NOVA "+energy+"%",320,735,470,789,GOLD,energy>=100);
        }
        void paused(Canvas c){rect(c,0,0,480,800,0,Color.argb(225,7,11,25));text(c,"PAUSED",240,310,39,WHITE,true);button(c,"RESUME",48,370,432,430,CY,true);button(c,"END RUN",48,449,432,509,MG,true);}
        void gameOver(Canvas c){text(c,"RIFT COLLAPSED",240,140,35,MG,true);text(c,"SCORE",240,190,18,MUTED,true);text(c,""+score,240,246,52,WHITE,true);text(c,"WAVE "+wave+"  •  "+kills+" TARGETS",240,280,19,MUTED,true);
            rect(c,32,310,448,420,16,PANEL);text(c,"RUN REWARD",240,341,17,MUTED,true);text(c,"+"+(runReward*(doubled?2:1))+" CR",240,388,36,GOLD,true);text(c,"TOTAL  "+credits+" CR",240,450,22,WHITE,true);
            button(c,doubled?"BONUS CLAIMED":rewarded!=null?"WATCH AD: DOUBLE CREDITS":"CHECK / WATCH BONUS AD",32,477,448,541,GOLD,!doubled&&runReward>0);
            text(c,"Optional • original reward already saved",240,565,15,MUTED,true);
            button(c,"PLAY AGAIN",32,584,448,642,CY,true);button(c,"HANGAR",32,652,448,706,WHITE,true);button(c,"MAIN MENU",32,737,448,785,MUTED,true);
        }
        boolean in(float a,float b,float l,float t,float r,float bot){return a>=l&&a<=r&&b>=t&&b<=bot;}
        @Override public boolean onTouchEvent(MotionEvent e){if(showing)return true;int action=e.getActionMasked(),index=e.getActionIndex();float a=(e.getX(index)-ox)/scale,b=(e.getY(index)-oy)/scale;int id=e.getPointerId(index);
            if(action==MotionEvent.ACTION_DOWN||action==MotionEvent.ACTION_POINTER_DOWN){
                if(state==2){if(in(a,b,405,0,480,65)){pauseGame();return true;}if(b>=725){if(a<160){phase=1-phase;shiftFx=.2f;burst(x,y,phaseColor(phase),12);beep(android.media.ToneGenerator.TONE_PROP_BEEP2,45);}else if(a<315)dash();else pulse();return true;}if(b>85&&moveId==-1){moveId=id;tx=clamp(a,25,455);ty=clamp(b-22,105,700);}return true;}
                if(action!=MotionEvent.ACTION_DOWN)return true;
                if(state==0){if(in(a,b,48,455,432,520))start();else if(in(a,b,48,535,432,596))state=1;else if(in(a,b,48,611,432,665))state=6;else if(in(a,b,48,680,234,723))new AlertDialog.Builder(MainActivity.this).setTitle("Flight manual").setMessage("Drag anywhere in the arena to move. Your ship fires automatically. SHIFT changes cyan/pink polarity. Absorb bullets matching your color to charge NOVA. Opposite colors damage your hull. DASH gives a short invulnerable burst. NOVA clears hostile bullets. Pick random mutations every two waves; collect repair, energy and shield drops. Complete a contract for bonus credits. Spend credits in the hangar. Ads are optional and credits have no real-world value.").setPositiveButton("Fly",null).show();else if(in(a,b,246,680,432,723))privacy();}
                else if(state==1){if(b>=80&&b<=130)shopTab=Math.min(2,Math.max(0,(int)(a/160)));else if(b>=155&&b<655){int i=(int)((b-155)/125);if(i<(shopTab==0?4:3)&&a>=265&&((b-155)%125)>=66&&((b-155)%125)<=104)buy(i);}else if(b>=737)state=0;}
                else if(state==3){if(in(a,b,48,370,432,430)){state=2;last=0;}else if(in(a,b,48,449,432,509)){state=2;die();}}
                else if(state==5){if(a>=24&&a<=456&&b>=215&&b<661){int k=(int)((b-215)/156);if(k<3&&(b-215)%156<=134)pickMod(k);}}else if(state==6){if(in(a,b,30,595,450,655))save.edit().putBoolean("sound",!save.getBoolean("sound",true)).apply();else if(b>=737)state=0;}else if(state==4){if(in(a,b,32,477,448,541))offerDouble();else if(in(a,b,32,584,448,642))start();else if(in(a,b,32,652,448,706))state=1;else if(b>=737)state=0;}
                invalidate();return true;
            }
            if(action==MotionEvent.ACTION_MOVE&&state==2&&moveId!=-1){int i=e.findPointerIndex(moveId);if(i>=0){tx=clamp((e.getX(i)-ox)/scale,25,455);ty=clamp((e.getY(i)-oy)/scale-22,105,700);}return true;}
            if(action==MotionEvent.ACTION_CANCEL||((action==MotionEvent.ACTION_UP||action==MotionEvent.ACTION_POINTER_UP)&&id==moveId))moveId=-1;return true;
        }
        class Enemy {float x,y,baseX,t,cool,hp,maxHp,radius;int type,phase;Enemy(float a,float b,int kind,int q,int w){x=baseX=a;y=b;type=kind;phase=q;radius=type==3?48:type==4?23:type==2?20:15;maxHp=hp=type==3?42+w*5:(type==4?8:type==2?5:type==1?3:2)+w*.48f;cool=.6f+random.nextFloat();}}
        class Shot {float x,y,vx,vy,dmg;int phase,color,pierce;HashSet<Enemy> hit=new HashSet<>();Shot(float a,float b,float u,float v,float d,int q,int c,int n){x=a;y=b;vx=u;vy=v;dmg=d;phase=q;color=c;pierce=n;}}
        class Spark {float x,y,vx,vy,life=.6f;int color;Spark(float a,float b,float u,float v,int c){x=a;y=b;vx=u;vy=v;color=c;}}
    }
}
