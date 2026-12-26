package org.safehouse.android;

import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.os.Bundle;
import com.recomplauncher.savedoor.RecompSaveDoor;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import org.json.JSONException;
import org.json.JSONObject;
import org.libsdl.app.SDLActivity;

/** The desktop launcher (launcher/main.cpp) rendered natively through SDL's Android bridge and OpenGL ES. */
public class LauncherActivity extends SDLActivity {
    private DebugCapture capture;
    @Override protected String[] getLibraries() { return new String[] {"SDL2", "safehouse"}; }
    @Override protected String[] getArguments() {
        String[] args = getIntent().getStringArrayExtra("arguments");
        return args == null ? new String[0] : args;
    }
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (mBrokenLibraries) return;
        // The launcher keeps its install and game supervision threads running while the game or the document
        // picker has the foreground.
        SDLActivity.nativeSetenv("SDL_ANDROID_BLOCK_ON_PAUSE", "0");
        NativeBridge.initialize(this);
        DesktopMode.apply(this);
        capture = DebugCapture.start(this, mSurface, null);
    }
    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        NativeBridge.selectionResult(request, result, data);
    }
    volatile boolean resumed;
    @Override protected void onResume() {
        super.onResume(); DesktopMode.apply(this);
        updateSaveDoor();
        resumed = true;
        NativeBridge.resumeRunningGame(this);   // (back from Recents or the icon while a game runs: the game's activity)
    }
    @Override protected void onPause() { resumed = false; updateSaveDoor(); super.onPause(); }
    /** RecompLauncher's save door (AndroidManifest.xml) only knows the default save folder. While Settings > Games "Keep
     *  saves in" names another one (backend.h customSaveRoot), it is off: RecompLauncher would find old saves or none
     *  there, and put cloud saves back where the games do not read them. */
    private void updateSaveDoor() {
        File file = new File(getFilesDir(), "config/SafeHouse/launcher.json");
        boolean custom = false;
        if (file.isFile()) {
            byte[] text = new byte[(int) file.length()];
            try (DataInputStream in = new DataInputStream(new FileInputStream(file))) {
                in.readFully(text);
                custom = !new JSONObject(new String(text, StandardCharsets.UTF_8)).optString("user_dir").isEmpty();
            } catch (IOException | JSONException error) { return; }   // (being written, or damaged: as it was)
        }
        getPackageManager().setComponentEnabledSetting(new ComponentName(this, RecompSaveDoor.class),
            custom ? PackageManager.COMPONENT_ENABLED_STATE_DISABLED : PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
            PackageManager.DONT_KILL_APP);
    }
    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);   // (NativeBridge.resumeRunningGame reads "game-asked": the game's own showLauncher)
    }
    @Override public void onConfigurationChanged(Configuration config) {
        super.onConfigurationChanged(config); DesktopMode.apply(this);
    }
    @Override public void onMultiWindowModeChanged(boolean multiWindow, Configuration config) {
        super.onMultiWindowModeChanged(multiWindow, config); DesktopMode.apply(this);
    }
    @Override protected void onDestroy() { if (capture != null) capture.stop(); super.onDestroy(); }
    @Override public void setOrientationBis(int width, int height, boolean resizable, String hint) {
        super.setOrientationBis(width, height, resizable, hint); DesktopMode.apply(this);
    }
}
