import android.app.ActivityTaskManager;
import android.app.KeyguardManager;
import android.content.Context;
import android.content.Intent;
import android.os.Handler;
import android.os.PowerManager;
import android.os.Vibrator;
import android.provider.Settings;
import android.view.KeyEvent;
import org.lineageos.cityman.keyhandler.KeyHandler;

/** Drives the key handler as PhoneWindowManager does; prints one line per scenario. */
public class Host {
    static KeyHandler handler;
    static long id = 1;

    static boolean send(int action, int scan, long down) {
        KeyEvent e = new KeyEvent(action, scan, down, 0);
        boolean passed = handler.handleKeyEvent(e) != null;
        if (passed) {
            handler.handleKeyEvent(e); // second call for a key passed on
        }
        return passed;
    }

    static void press(String name, boolean screen, boolean locked, String front, long holdMs) {
        PowerManager.interactive = screen;
        KeyguardManager.locked = locked;
        ActivityTaskManager.front = front;
        Context.STARTED.clear();
        Vibrator.count = 0;
        long down = id++;
        boolean passDown = send(0, 0x210, down);
        passDown |= send(0, 0x2fe, down);
        Handler.advance(0);
        String atPress = String.join(",", Context.STARTED);
        Handler.advance(Math.min(holdMs, 999));
        String before1s = String.join(",", Context.STARTED);
        Handler.advance(Math.max(0, holdMs - 999));
        boolean passUp = send(1, 0x2fe, down);
        send(1, 0x210, down);
        Handler.advance(2000);
        System.out.println(name + " press=" + atPress + " at999=" + before1s
                + " total=" + String.join(",", Context.STARTED)
                + " down=" + passDown + " up=" + passUp + " vib=" + Vibrator.count);
    }

    public static void main(String[] args) {
        handler = new KeyHandler(new Context());
        press("unlocked", true, false, null, 100);
        press("unlockedHeld", true, false, null, 3000);
        press("lockedShort", true, true, null, 900);
        press("lockedHeld", true, true, null, 1000);
        press("offShort", false, true, null, 500);
        press("offHeld", false, true, null, 1500);
        press("offUnlockedHeld", false, false, null, 1500);
        press("cameraFront", true, false, "org.lineageos.lumiacamera", 1500);
        press("cameraFrontScreenOff", false, true, "org.lineageos.lumiacamera", 1500);
        Settings.Secure.V.put("lumia_camera_key_long", "app:a/b");
        press("longActionShortPress", true, false, null, 100);
        Settings.Secure.V.clear();
        ActivityTaskManager.front = "org.lineageos.lumiacamera";
        Context.STARTED.clear();
        Context.screenOff.onReceive(null, new Intent(Intent.ACTION_SCREEN_OFF));
        System.out.println("screenOff total=" + String.join(",", Context.STARTED));
    }
}
