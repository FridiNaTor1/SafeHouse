package org.safehouse.android;

import android.app.ActivityManager;
import android.app.Service;
import android.content.Intent;
import android.os.IBinder;
import android.system.ErrnoException;
import android.system.Os;
import java.util.Arrays;

/** The games' windowless tools (Sly 2's --convert for the install, --export-textures, --ps3-hd-textures; Sly 3's
 * --convert-worlds) in their own process; the intent's "program" names the game library. */
public final class RuntimeToolService extends Service {
    private boolean started;

    // This service has its own one-shot process. Do not change the launcher's or game's worker limits.
    private void configureConversion(String[] args) {
        if (args == null || (!Arrays.asList(args).contains("--convert")
                && !Arrays.asList(args).contains("--convert-worlds"))) return;
        try {
            ActivityManager manager = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
            if (manager == null) return;
            ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
            manager.getMemoryInfo(memory);
            ConversionBudget budget = ConversionBudget.choose(memory.totalMem, memory.availMem,
                    memory.threshold, memory.lowMemory || manager.isLowRamDevice(),
                    Runtime.getRuntime().availableProcessors());
            Os.setenv("SLY_ANDROID_CONVERT_BUDGET_MB", Integer.toString(budget.mib), true);
            Os.setenv("SLY_ANDROID_CONVERT_THREADS", Integer.toString(budget.threads), true);
        } catch (ErrnoException | RuntimeException ignored) {
            // Native defaults are conservative if a vendor's memory service is unavailable.
        }
    }

    @Override public IBinder onBind(Intent intent) { return null; }
    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (started || intent == null) return START_NOT_STICKY;
        started = true;
        new Thread(() -> {
            int result = 1;
            try {
                final String program = NativeBridge.gameLibrary(intent);
                System.loadLibrary("SDL2"); System.loadLibrary(program);
                NativeBridge.initializeService(this);
                NativeBridge.attachChild(intent);
                String[] args = intent.getStringArrayExtra("arguments");
                configureConversion(args);
                result = NativeBridge.nativeRunRuntime(program, args == null ? new String[0] : args);
            } catch (Throwable error) { System.err.println("Runtime check failed: " + error.getClass().getSimpleName()); }
            finally {
                NativeBridge.reportExit(result); stopSelf();
                android.os.Process.killProcess(android.os.Process.myPid());
            }
        }, "SafeHouse runtime check").start();
        return START_NOT_STICKY;
    }
}
