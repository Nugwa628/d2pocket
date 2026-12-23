package com.d2pocket.app;

import android.os.Build;
import android.os.Bundle;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

import java.io.File;

import org.libsdl.app.SDLActivity;

public class D2PocketActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL3", "main" };
    }

    /**
     * The game's command line. The in-game view is 16:9; the boolean extra "nowide" keeps it 4:3:
     * adb shell am start -n com.d2pocket.app/.D2PocketActivity --ez nowide true
     */
    @Override
    protected String[] getArguments() {
        if (getIntent() != null && getIntent().getBooleanExtra("nowide", false)) {
            return new String[] { "-nowide" };
        }
        return super.getArguments();
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Export app storage paths before super.onCreate() loads libmain.so so C++ .init_array
        // constructors can resolve InstallDir/HomeDir before SDL.setupJNI() initializes mActivityClass.
        exportStoragePaths();
        super.onCreate(savedInstanceState);
        disableFocusHighlight();
        Window window = getWindow();
        if (window != null) {
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }
        applyImmersiveFullscreen();
    }

    // Once a hardware key leaves touch mode, Android outlines whichever view gains the focus.
    private void disableFocusHighlight() {
        if (mSurface == null) {
            return;
        }
        mSurface.setDefaultFocusHighlightEnabled(false);
        // SDL adds its text edit later, and focuses it only after adding it.
        mLayout.setOnHierarchyChangeListener(new ViewGroup.OnHierarchyChangeListener() {
            @Override
            public void onChildViewAdded(View parent, View child) {
                child.setDefaultFocusHighlightEnabled(false);
            }

            @Override
            public void onChildViewRemoved(View parent, View child) {
            }
        });
    }

    private void exportStoragePaths() {
        setEnvIfPresent("D2POCKET_INTERNAL_DIR", getFilesDir());
        setEnvIfPresent("D2POCKET_EXTERNAL_DIR", getExternalFilesDir(null));
        setEnvIfPresent("D2POCKET_CACHE_DIR", getCacheDir());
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

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyImmersiveFullscreen();
        }
    }

    @SuppressWarnings("deprecation")
    private void applyImmersiveFullscreen() {
        Window window = getWindow();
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
