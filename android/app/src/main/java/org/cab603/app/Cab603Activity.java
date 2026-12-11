// Cab603 on Android: SDL's activity, with SDL built into our libmain.so.
package org.cab603.app;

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
}
