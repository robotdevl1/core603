// Cab603 on Android: SDL's activity, with SDL built into our libmain.so.
package org.cab603.app;

import android.content.Context;
import android.net.wifi.WifiManager;

import org.libsdl.app.SDLActivity;

public class Cab603Activity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }

    // tests: the program's options from the launch, as on the PC
    // (adb shell am start -n org.cab603.app/.Cab603Activity --es args "--frames 3600 ...")
    @Override
    protected String[] getArguments() {
        String a = getIntent() != null ? getIntent().getStringExtra("args") : null;
        return a == null || a.trim().isEmpty() ? new String[0] : a.trim().split("\\s+");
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
                    multicastLock = wifi.createMulticastLock("cab603-link");
                    multicastLock.setReferenceCounted(false);
                }
            }
            if (multicastLock != null) multicastLock.acquire();
        } catch (RuntimeException e) {
            android.util.Log.w("Cab603", "no multicast lock: " + e);
        }
    }

    @Override
    protected void onPause() {
        if (multicastLock != null && multicastLock.isHeld()) multicastLock.release();
        super.onPause();
    }
}
