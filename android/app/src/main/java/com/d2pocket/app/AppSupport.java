package com.d2pocket.app;

import android.content.Context;
import android.os.Build;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

import java.io.File;

/** What the game's activity and the setup screen share. */
final class AppSupport {
    private AppSupport() {
    }

    /** Before libmain.so loads: its static constructors look the folders up. */
    static void exportStoragePaths(Context context) {
        setEnvIfPresent("D2POCKET_INTERNAL_DIR", context.getFilesDir());
        setEnvIfPresent("D2POCKET_EXTERNAL_DIR", context.getExternalFilesDir(null));
        setEnvIfPresent("D2POCKET_CACHE_DIR", context.getCacheDir());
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
