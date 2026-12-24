package com.d2pocket.app;

import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

public class D2PocketActivity extends SDLActivity {
    /** The longest onStop waits for a save, twice: well below Android's limit of 10 s. */
    private static final int SAVE_WAIT_MS = 1500;

    private static boolean sCreated;

    /** Asks the game to save; returns what nativeWaitSaved waits for, 0 when there is nothing to save. */
    static native int nativeAskSave();

    static native void nativeWaitSaved(int ask, int ms);

    /** From the title menu's buttons, on SDL's thread, by Phone::Open (Phone.h has the numbers): 0 for the mods, 1 for the files. */
    static void openLibrary(int page) {
        // A stub, W4's to fill: Phone::HasLibrary is false, so there are no such buttons yet.
    }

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
        if (sCreated) {
            restart();
        }
        sCreated = true;
        // Export app storage paths before super.onCreate() loads libmain.so so C++ .init_array
        // constructors can resolve InstallDir/HomeDir before SDL.setupJNI() initializes mActivityClass.
        AppSupport.exportStoragePaths(this);
        super.onCreate(savedInstanceState);
        if (!mBrokenLibraries && !canPlay()) {
            openSetup();
            return;
        }
        disableFocusHighlight();
        Window window = getWindow();
        if (window != null) {
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }
        AppSupport.applyImmersiveFullscreen(getWindow());
    }

    /** SDL can't start twice in one process, and Android makes the activity again for a change the manifest can't name. */
    private void restart() {
        startActivity(new Intent(this, RestartActivity.class).putExtras(getIntent())
                .putExtra(RestartActivity.EXTRA_PID, Process.myPid()));
        finishAndRemoveTask();
        // System.exit would run the destructors of libmain.so under a game thread that is still ending.
        Process.killProcess(Process.myPid());
    }

    private boolean canPlay() {
        return OpenLock.tryHold(this) && PhoneSetup.hasAllFiles(AppSupport.dataDir(this));
    }

    /** SDL's main has not run yet, and SDL can't start twice in one process: the next start gets a new one. */
    private void openSetup() {
        OpenLock.release();
        startActivity(new Intent(this, SetupActivity.class).putExtras(getIntent()));
        finishAndRemoveTask();
        System.exit(0);
    }

    private static boolean isGameRunning() {
        return !mBrokenLibraries && mSDLThread != null;
    }

    @Override
    protected void onPause() {
        // SDL's thread runs on until onStop, so the save is normally over by then.
        if (isGameRunning()) {
            nativeAskSave();
        }
        super.onPause();
    }

    @Override
    protected void onStop() {
        if (!isGameRunning()) {
            super.onStop();
            return;
        }
        // Asked again, as the game may have gone on since onPause.
        int ask = nativeAskSave();
        nativeWaitSaved(ask, SAVE_WAIT_MS);
        super.onStop();
        // Where no frame ran, SDL's pause makes the game save. Until onStop returns the process is not frozen.
        nativeWaitSaved(ask, SAVE_WAIT_MS);
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        // A game that is still ending keeps the lock; it goes with the process.
        if (mSDLThread == null || !mSDLThread.isAlive()) {
            OpenLock.release();
        }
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

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            AppSupport.applyImmersiveFullscreen(getWindow());
        }
    }
}
