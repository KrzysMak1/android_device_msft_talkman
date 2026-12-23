# Minimal Android classes, enough to compile CitymanKeyHandler on the host.
# File name (dotted) -> source. Times are virtual: Host.advance() runs the queue.
STUBS = {
"android.os.SystemProperties": """public class SystemProperties {
    public static boolean getBoolean(String k, boolean d) {
        String v = System.getProperty(k); return v == null ? d : v.equals("true"); } }""",
"android.os.Handler": """import java.util.*;
public class Handler {
    static final class M { long at; long seq; Runnable r; }
    public static long now = 0; static long seq = 0;
    static final List<M> Q = new ArrayList<>();
    public void post(Runnable r) { postDelayed(r, 0); }
    public void postDelayed(Runnable r, long d) { M m = new M(); m.at = now + d; m.seq = seq++; m.r = r; Q.add(m); }
    public void removeCallbacks(Runnable r) { Q.removeIf(m -> m.r == r); }
    public static void advance(long ms) {
        long end = now + ms;
        while (true) {
            M best = null;
            for (M m : Q) if (m.at <= end && (best == null || m.at < best.at || (m.at == best.at && m.seq < best.seq))) best = m;
            if (best == null) break;
            Q.remove(best); now = best.at; best.r.run();
        }
        now = end; } }""",
"android.os.PowerManager": """public class PowerManager {
    public static boolean interactive = true;
    public static final int PARTIAL_WAKE_LOCK = 1, WAKE_REASON_CAMERA_LAUNCH = 2;
    public boolean isInteractive() { return interactive; }
    public void wakeUp(long t, int r, String s) { interactive = true; }
    public WakeLock newWakeLock(int l, String t) { return new WakeLock(); }
    public static class WakeLock { boolean h;
        public void setReferenceCounted(boolean b) {} public void acquire(long ms) { h = true; }
        public boolean isHeld() { return h; } public void release() { h = false; } } }""",
"android.os.RemoteException": "public class RemoteException extends Exception {}",
"android.os.SystemClock": "public class SystemClock { public static long uptimeMillis() { return Handler.now; } }",
"android.os.UserHandle": "public class UserHandle { public static final int USER_CURRENT = -2, USER_ALL = -1; public static final UserHandle CURRENT = new UserHandle(), ALL = new UserHandle(); }",
"android.os.VibrationEffect": "public class VibrationEffect { public static final int DEFAULT_AMPLITUDE = -1; public static VibrationEffect createOneShot(long a, int b) { return new VibrationEffect(); } }",
"android.os.Vibrator": "public class Vibrator { public static int count; public boolean hasVibrator() { return true; } public void vibrate(VibrationEffect e, android.media.AudioAttributes a) { count++; } }",
"android.util.Log": "public class Log { public static int w(String t, String m) { return 0; } public static int w(String t, String m, Throwable e) { return 0; } }",
"android.net.Uri": "public class Uri {}",
"android.provider.Settings": """import java.util.*;
public class Settings { public static class Secure {
    public static final Map<String, String> V = new HashMap<>();
    public static String getStringForUser(android.content.ContentResolver r, String k, int u) { return V.get(k); }
    public static int getIntForUser(android.content.ContentResolver r, String k, int d, int u) { return V.containsKey(k) ? Integer.parseInt(V.get(k)) : d; }
    public static boolean putStringForUser(android.content.ContentResolver r, String k, String v, int u) { V.put(k, v); return true; }
    public static boolean putIntForUser(android.content.ContentResolver r, String k, int v, int u) { V.put(k, "" + v); return true; }
    public static android.net.Uri getUriFor(String k) { return new android.net.Uri(); } } }""",
"android.provider.MediaStore": """public class MediaStore {
    public static final String INTENT_ACTION_STILL_IMAGE_CAMERA = "still", INTENT_ACTION_STILL_IMAGE_CAMERA_SECURE = "secure", ACTION_IMAGE_CAPTURE = "capture"; }""",
"android.view.KeyEvent": """public class KeyEvent {
    public static final int ACTION_DOWN = 0, ACTION_UP = 1;
    private final int action, scan, repeat; private final long down;
    public KeyEvent(int action, int scan, long down, int repeat) { this.action = action; this.scan = scan; this.down = down; this.repeat = repeat; }
    public int getAction() { return action; } public int getScanCode() { return scan; }
    public long getDownTime() { return down; } public int getRepeatCount() { return repeat; }
    public boolean isCanceled() { return false; } }""",
"android.view.WindowManagerGlobal": """public class WindowManagerGlobal {
    public static class W { public void dismissKeyguard(Object a, Object b) throws android.os.RemoteException {} }
    public static W getWindowManagerService() { return new W(); } }""",
"com.android.internal.os.BackgroundThread": "public class BackgroundThread { public static android.os.Handler getHandler() { return new android.os.Handler(); } }",
"com.android.internal.os.DeviceKeyHandler": "public interface DeviceKeyHandler { android.view.KeyEvent handleKeyEvent(android.view.KeyEvent e); }",
"android.media.AudioAttributes": """public class AudioAttributes {
    public static final int USAGE_ASSISTANCE_SONIFICATION = 13, CONTENT_TYPE_SONIFICATION = 4;
    public static class Builder { public Builder setUsage(int u) { return this; } public Builder setContentType(int c) { return this; }
        public AudioAttributes build() { return new AudioAttributes(); } } }""",
"android.media.AudioManager": "public class AudioManager { public java.util.List<Object> getActiveRecordingConfigurations() { return new java.util.ArrayList<>(); } }",
"android.hardware.camera2.CameraAccessException": "public class CameraAccessException extends Exception {}",
"android.hardware.camera2.CameraCharacteristics": """public class CameraCharacteristics {
    public static class Key<T> {}
    public static final Key<Boolean> FLASH_INFO_AVAILABLE = new Key<>(); public static final Key<Integer> LENS_FACING = new Key<>();
    public static final int LENS_FACING_BACK = 1;
    public <T> T get(Key<T> k) { return null; } }""",
"android.hardware.camera2.CameraManager": """public class CameraManager {
    public static abstract class TorchCallback { public void onTorchModeChanged(String i, boolean e) {} public void onTorchModeUnavailable(String i) {} }
    public void registerTorchCallback(TorchCallback c, android.os.Handler h) {}
    public String[] getCameraIdList() throws CameraAccessException { return new String[0]; }
    public CameraCharacteristics getCameraCharacteristics(String i) throws CameraAccessException { return new CameraCharacteristics(); }
    public void setTorchMode(String i, boolean e) throws CameraAccessException {} }""",
"android.app.ActivityManager": """public class ActivityManager {
    public static final int PROCESS_STATE_TOP = 2;
    public static int getCurrentUser() { return 0; }
    public static class S { public int getUidProcessState(int u, String p) throws android.os.RemoteException { return PROCESS_STATE_TOP; } }
    public static S getService() { return new S(); } }""",
"android.app.ActivityTaskManager": """public class ActivityTaskManager {
    public static String front = null;
    public static class RootTaskInfo { public android.content.ComponentName topActivity; }
    public static class S { public RootTaskInfo getFocusedRootTaskInfo() throws android.os.RemoteException {
        RootTaskInfo t = new RootTaskInfo(); if (front != null) t.topActivity = new android.content.ComponentName(front, "A"); return t; } }
    public static S getService() { return new S(); } }""",
"android.app.KeyguardManager": "public class KeyguardManager { public static boolean locked; public boolean isKeyguardLocked() { return locked; } }",
"android.content.ActivityNotFoundException": "public class ActivityNotFoundException extends RuntimeException {}",
"android.content.BroadcastReceiver": "public abstract class BroadcastReceiver { public abstract void onReceive(Context c, Intent i); }",
"android.content.ComponentName": """public class ComponentName { final String p, c;
    public ComponentName(String p, String c) { this.p = p; this.c = c; } public String getPackageName() { return p; }
    public String flattenToString() { return p + "/" + c; }
    public static ComponentName unflattenFromString(String s) { String[] a = s.split("/"); return a.length == 2 ? new ComponentName(a[0], a[1]) : null; } }""",
"android.content.ContentResolver": "public class ContentResolver {}",
"android.content.Context": """import java.util.*;
public class Context {
    public static final List<String> STARTED = new ArrayList<>();
    public static BroadcastReceiver screenOff;
    @SuppressWarnings("unchecked")
    public <T> T getSystemService(Class<T> c) { try { return (T) c.getDeclaredConstructor().newInstance(); } catch (Exception e) { throw new Error(e); } }
    public void registerReceiverAsUser(BroadcastReceiver r, android.os.UserHandle u, IntentFilter f, String p, android.os.Handler h) { screenOff = r; }
    public android.content.pm.PackageManager getPackageManager() { return new android.content.pm.PackageManager(); }
    public ContentResolver getContentResolver() { return new ContentResolver(); }
    public String getOpPackageName() { return "android"; }
    public void startActivityAsUser(Intent i, android.os.UserHandle u) { STARTED.add(i.action); } }""",
"android.content.Intent": """public class Intent {
    public static final String ACTION_SCREEN_OFF = "off", ACTION_MAIN = "main", CATEGORY_HOME = "home", CATEGORY_LAUNCHER = "launcher";
    public static final int FLAG_ACTIVITY_NEW_TASK = 1, FLAG_ACTIVITY_RESET_TASK_IF_NEEDED = 2;
    public final String action;
    public Intent(String a) { action = a; }
    public Intent addFlags(int f) { return this; } public Intent addCategory(String c) { return this; }
    public Intent setComponent(ComponentName c) { return this; } public Intent setPackage(String p) { return this; } }""",
"android.content.IntentFilter": "public class IntentFilter { public IntentFilter(String a) {} }",
"android.content.pm.ApplicationInfo": "public class ApplicationInfo { public static final int FLAG_SYSTEM = 1; public int flags; }",
"android.content.pm.ResolveInfo": "public class ResolveInfo { public static class A { public String packageName; public ApplicationInfo applicationInfo; } public A activityInfo; }",
"android.content.pm.PackageManager": """import java.util.*;
public class PackageManager {
    public static final int MATCH_DEFAULT_ONLY = 0x10000;
    public static class NameNotFoundException extends Exception {}
    public int getPackageUidAsUser(String p, int u) throws NameNotFoundException { return 10000; }
    public List<ResolveInfo> queryIntentActivitiesAsUser(android.content.Intent i, int f, int u) {
        List<ResolveInfo> l = new ArrayList<>(); l.add(new ResolveInfo()); return l; }
    public ResolveInfo resolveActivityAsUser(android.content.Intent i, int f, int u) { return null; } }""",
}
