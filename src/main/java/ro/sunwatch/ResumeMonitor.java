package ro.sunwatch;
import android.content.*;
public class ResumeMonitor extends BroadcastReceiver {
    @Override public void onReceive(Context c,Intent intent) {
        if(Intent.ACTION_BOOT_COMPLETED.equals(intent.getAction()) && c.getSharedPreferences("solar",0).getBoolean("enabled",false))
            c.startForegroundService(new Intent(c,Monitor.class));
    }
}