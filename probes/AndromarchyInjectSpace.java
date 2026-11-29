import android.os.SystemClock;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import java.lang.reflect.Method;

public final class AndromarchyInjectSpace {
    public static void main(String[] args) throws Exception {
        int repetitions = Integer.parseInt(args[0]);
        int intervalMs = Integer.parseInt(args[1]);
        Class<?> manager = Class.forName("android.hardware.input.InputManagerGlobal");
        Object input = manager.getMethod("getInstance").invoke(null);
        Method inject = manager.getMethod("injectInputEvent", InputEvent.class, int.class);
        for (int i = 0; i < repetitions; i++) {
            long uptime = SystemClock.uptimeMillis();
            KeyEvent down = new KeyEvent(uptime, uptime, KeyEvent.ACTION_DOWN,
                KeyEvent.KEYCODE_SPACE, 0, 0, KeyCharacterMap.VIRTUAL_KEYBOARD,
                0, 0, InputDevice.SOURCE_KEYBOARD);
            long before = SystemClock.elapsedRealtimeNanos();
            boolean success = (Boolean) inject.invoke(input, down, 0);
            long after = SystemClock.elapsedRealtimeNanos();
            if (!success) throw new IllegalStateException("InputDispatcher rejected key down");
            boolean released = (Boolean) inject.invoke(input,
                KeyEvent.changeAction(down, KeyEvent.ACTION_UP), 0);
            if (!released) throw new IllegalStateException("InputDispatcher rejected key up");
            System.out.printf("inject %d %d %d%n", i + 1, before, after);
            System.out.flush();
            SystemClock.sleep(intervalMs);
        }
    }
}
