// A core603 game on Android: SDL's activity, with SDL built into the game's libmain.so.
// The game's own activity extends this one (its name stays the app's component:
// src/games/android/ for Cab603); nothing here names a game.
package org.core603;

import android.content.Context;
import android.net.wifi.WifiManager;

import org.libsdl.app.SDLActivity;

public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    // tests: the program's options from the launch, as on the PC
    // (adb shell am start -n <app id>/<the game's activity> --es args "--frames 3600 ...")
    @Override
    protected String[] getArguments() {
        String a = getIntent() != null ? getIntent().getStringExtra("args") : null;
        return a == null || a.trim().isEmpty() ? new String[0] : a.trim().split("\\s+");
    }

    // The program runs once per process: its globals and threads are not made for a second
    // main(), and SDL's onCreate ends a process it finds used with System.exit while the new
    // window is already up, which looks like a crash at the second start (Cab603's issue
    // #12). So the process goes when both the program and its window are done, whichever is
    // last (the program may still be saving); killed, not exited: exit runs the C++
    // destructors under threads still running.
    private static boolean mainDone, windowDone;

    private static synchronized void done(boolean main) {
        if (main) mainDone = true; else windowDone = true;
        if (mainDone && windowDone)
            new android.os.Handler(android.os.Looper.getMainLooper()).post(() -> android.os.Process.killProcess(android.os.Process.myPid()));
    }

    @Override
    protected void main() {
        super.main();
        done(true);
    }

    @Override
    protected void onDestroy() {
        final boolean closing = isFinishing();   // (not when Android only makes the window anew)
        super.onDestroy();
        if (closing) done(false);
    }

    // linked play: Wi-Fi drops broadcast packets (the host's beacon) unless an app
    // holds a multicast lock; held only while the app is in front (battery)
    private WifiManager.MulticastLock multicastLock;

    @Override
    protected void onResume() {
        super.onResume();
        try {
            if (multicastLock == null) {
                WifiManager wifi = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
                if (wifi != null) {
                    multicastLock = wifi.createMulticastLock("core603-link");
                    multicastLock.setReferenceCounted(false);
                }
            }
            if (multicastLock != null) multicastLock.acquire();
        } catch (RuntimeException e) {
            android.util.Log.w("core603", "no multicast lock: " + e);
        }
    }

    @Override
    protected void onPause() {
        if (multicastLock != null && multicastLock.isHeld()) multicastLock.release();
        super.onPause();
    }
}
