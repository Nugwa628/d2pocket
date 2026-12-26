package com.d2pocket.app;

import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

public class D2PocketActivity extends SDLActivity {
    /** The longest onStop waits for a save, twice: well below Android's limit of 10 s. */
    private static final int SAVE_WAIT_MS = 1500;
    private static final int RESTART_WAIT_MS = 4000;

    private static boolean sCreated;
    private static String sGame = PhoneSetup.DIABLO_2;  // what this process plays

    /** Asks the game to save; returns what nativeWaitSaved waits for, 0 when there is nothing to save. */
    static native int nativeAskSave();

    static native void nativeWaitSaved(int ask, int ms);

    /** Phone::NoteAway. */
    static native void nativeNoteAway(boolean away);

    /** Whether the game last asked for text input (Pad::SetTextEntry). */
    static native boolean nativeWantsText();

    /** From the title menu's buttons, on SDL's thread, by Phone::Open (Phone.h has the numbers): 0 for the mods, 1 for the files. */
    static void openLibrary(int page) {
        D2PocketActivity activity = (D2PocketActivity) mSingleton;
        activity.runOnUiThread(() -> activity.leaveForSetup(
                page == 0 ? SetupActivity.PAGE_MODS : SetupActivity.PAGE_FILES));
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
            WifiService.endGame(RESTART_WAIT_MS);
            restart(savedInstanceState != null);
        }
        sCreated = true;
        WifiService.setContext(getApplicationContext());
        String choice = AppSupport.takeStartNext(this);
        AppSupport.exportMod(choice);
        sGame = choice != null ? choice : PhoneSetup.DIABLO_2;
        // Export app storage paths before super.onCreate() loads libmain.so so C++ .init_array
        // constructors can resolve InstallDir/HomeDir before SDL.setupJNI() initializes mActivityClass.
        AppSupport.exportStoragePaths(this);
        super.onCreate(savedInstanceState);
        String page = mBrokenLibraries ? null : pageBeforeGame(choice);
        if (page != null) {
            startSetup(page);
            return;
        }
        disableFocusHighlight();
        Window window = getWindow();
        if (window != null) {
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }
        AppSupport.applyImmersiveFullscreen(getWindow());
    }

    /**
     * SDL can't start twice in one process. remade: Android makes the activity again for a change the manifest can't
     * name, and the same game goes on; after Exit the process can be here still, and then the next start asks.
     */
    private void restart(boolean remade) {
        if (remade && AppSupport.readStartNext(this) == null) {
            AppSupport.writeStartNext(this, sGame);
        }
        startActivity(new Intent(this, RestartActivity.class).putExtras(getIntent())
                .putExtra(RestartActivity.EXTRA_PID, Process.myPid()));
        // RestartActivity ends this process. When this activity finishes or dies while it still starts, Android can lose the next one.
        SystemClock.sleep(RESTART_WAIT_MS);
        // System.exit would run the destructors of libmain.so under a game thread that is still ending.
        Process.killProcess(Process.myPid());
    }

    /** The setup page that has to come first; null when the game can start. */
    private String pageBeforeGame(String choice) {
        String dataDir = AppSupport.dataDir(this);
        if (!OpenLock.tryHold(this) || !PhoneSetup.hasAllFiles(dataDir)) {
            return SetupActivity.PAGE_ANY;
        }
        return PhoneSetup.mayStart(dataDir, AppSupport.sharedDir(this), choice) ? null : SetupActivity.PAGE_CHOOSE;
    }

    /**
     * From the title menu, where nothing is left to save. The process ends at once, as the lock is free for the setup and
     * the game's thread must not run on beside it. This activity has long started, so the page is not lost.
     */
    private void leaveForSetup(String page) {
        startSetup(page);
        Process.killProcess(Process.myPid());
    }

    /** Before SDL's main has run, onDestroy ends the process: ended while Android still starts it, the page can get lost. */
    private void startSetup(String page) {
        OpenLock.release();
        startActivity(new Intent(this, SetupActivity.class).putExtras(getIntent())
                .putExtra(SetupActivity.EXTRA_PAGE, page));
        finishAndRemoveTask();
    }

    private static boolean isGameRunning() {
        return !mBrokenLibraries && mSDLThread != null;
    }

    /** False also while SDL's thread still ends the game, which it does when the activity is gone too. */
    static boolean hasGameEnded() {
        return mSDLThread == null || !mSDLThread.isAlive();
    }

    @Override
    protected void onStart() {
        super.onStart();
        WifiService.setVisible(true);
    }

    @Override
    protected void onPause() {
        // SDL's thread runs on until onStop, so the save is normally over by then.
        if (isGameRunning()) {
            nativeNoteAway(true);
            nativeAskSave();
        }
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (isGameRunning()) {
            nativeNoteAway(false);
        }
    }

    @Override
    protected void onStop() {
        WifiService.setVisible(false);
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
        boolean finishing = isFinishing();  // SDL's ending thread finishes the activity, also when Android only makes it again
        WifiService.closeGame();
        super.onDestroy();
        if (finishing && WifiService.endsProcess()) {
            return;
        }
        // A game that is still ending keeps the lock; it goes with the process.
        if (hasGameEnded()) {
            OpenLock.release();
            if (finishing) {
                Process.killProcess(Process.myPid());  // SDL can't start twice in one process: the next start gets a new one
            }
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        if (requestCode == WifiService.ASK_NOTIFICATIONS) {
            WifiService.noteAnswer(this);
        } else {
            super.onRequestPermissionsResult(requestCode, permissions, grantResults);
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

    // Sticks, triggers and the D-pad reach only the focused view. SDL's text edit keeps the focus when the keyboard hides itself.
    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_JOYSTICK) && mTextEdit != null && mTextEdit.hasFocus()
                && !nativeWantsText()) {
            mSurface.requestFocus();
        }
        return super.dispatchGenericMotionEvent(event);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            AppSupport.applyImmersiveFullscreen(getWindow());
        }
    }
}
