package com.d2pocket.app;

import android.content.Context;
import android.os.Build;
import android.os.SystemClock;
import android.provider.Settings;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** What the game's activity and the setup screen share. */
final class AppSupport {
    private static final long START_NEXT_MS = 60000;

    private AppSupport() {
    }

    /** Before libmain.so loads: its static constructors look the folders up. */
    static void exportStoragePaths(Context context) {
        setEnvIfPresent("D2POCKET_INTERNAL_DIR", context.getFilesDir());
        setEnvIfPresent("D2POCKET_EXTERNAL_DIR", context.getExternalFilesDir(null));
        setEnvIfPresent("D2POCKET_CACHE_DIR", context.getCacheDir());
        File wifi = new File(context.getNoBackupFilesDir(), "wifi");
        setEnvIfPresent("D2POCKET_PRIVATE_DIR", wifi.mkdir() || wifi.isDirectory() ? wifi : null);
    }

    private static void setEnvIfPresent(String key, File dir) {
        if (dir == null) {
            return;
        }
        try {
            Os.setenv(key, dir.getAbsolutePath(), true);
        } catch (ErrnoException e) {
            Log.w("D2Pocket", "Failed to set " + key, e);
        }
    }

    /** The folder with the .mpq files; without shared storage the game looks in its own folder (KernelPaths.cpp). */
    static String dataDir(Context context) {
        File external = context.getExternalFilesDir(null);
        return external != null ? external.getAbsolutePath() : sharedDir(context);
    }

    /** The game's own folder: settings, Diablo II's saves and, in Mods, those of the mods (SharedDir in KernelPaths.cpp). */
    static String sharedDir(Context context) {
        return new File(context.getFilesDir(), "Diablo II").getAbsolutePath();
    }

    // ---- start.next: the game for the next start alone. Never an intent: Android replays old ones. ----

    private static File startNext(Context context) {
        return new File(context.getFilesDir(), "start.next");
    }

    private static int boots(Context context) {
        return Settings.Global.getInt(context.getContentResolver(), Settings.Global.BOOT_COUNT, 0);
    }

    /** choice: a mod's id or PhoneSetup.DIABLO_2. */
    static boolean writeStartNext(Context context, String choice) {
        File file = startNext(context);
        File fresh = new File(file.getPath() + ".new");
        String text = choice + "\n" + SystemClock.elapsedRealtime() + "\n" + boots(context) + "\n";
        try (FileOutputStream out = new FileOutputStream(fresh)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            Log.w("D2Pocket", "Failed to write start.next", e);
            return false;
        }
        return fresh.renameTo(file);
    }

    /** Null when there is none, or none of the last minute. */
    static String readStartNext(Context context) {
        File file = startNext(context);
        if (!file.exists()) {
            return null;
        }
        try {
            String[] lines = new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8).split("\n");
            if (lines.length != 3 || Integer.parseInt(lines[2]) != boots(context)) {
                return null;
            }
            long age = SystemClock.elapsedRealtime() - Long.parseLong(lines[1]);
            return age >= 0 && age <= START_NEXT_MS ? lines[0] : null;
        } catch (IOException | NumberFormatException e) {
            Log.w("D2Pocket", "Failed to read start.next", e);
            return null;
        }
    }

    /** It is gone before the game loads, so that a crash can't repeat by itself; one that can't go is not used. */
    static String takeStartNext(Context context) {
        String choice = readStartNext(context);
        File file = startNext(context);
        if (file.exists() && !file.delete()) {
            Log.w("D2Pocket", "Failed to delete start.next");
            return null;
        }
        return choice;
    }

    /** Before libmain.so loads: ModId in KernelPaths.cpp reads it once. */
    static void exportMod(String choice) {
        try {
            if (choice == null || choice.equals(PhoneSetup.DIABLO_2)) {
                Os.unsetenv("D2_MOD");
            } else {
                Os.setenv("D2_MOD", choice, true);
            }
        } catch (ErrnoException e) {
            throw new IllegalStateException(e);
        }
    }

    @SuppressWarnings("deprecation")
    static void applyImmersiveFullscreen(Window window) {
        if (window == null) {
            return;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setDecorFitsSystemWindows(false);
            WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            View decorView = window.getDecorView();
            if (decorView != null) {
                decorView.setSystemUiVisibility(
                        View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                                | View.SYSTEM_UI_FLAG_FULLSCREEN);
            }
        }
    }
}
