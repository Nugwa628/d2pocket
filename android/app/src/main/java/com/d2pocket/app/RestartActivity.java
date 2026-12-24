package com.d2pocket.app;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;

/** Ends the game's old process and starts the game again: only then are its files free. */
public class RestartActivity extends Activity {
    static final String EXTRA_PID = "com.d2pocket.app.PID";

    private static final int WAIT_MS = 3000;
    private static final int STEP_MS = 20;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Intent game = new Intent(this, D2PocketActivity.class).putExtras(getIntent());
        game.removeExtra(EXTRA_PID);
        int pid = getIntent().getIntExtra(EXTRA_PID, 0);
        if (pid > 0) {
            Process.killProcess(pid);
        }
        if (!waitForEnd(pid)) {
            Log.w("D2Pocket", "The game's old process has not ended");
        }
        startActivity(game);
        finish();
    }

    private static boolean waitForEnd(int pid) {
        long end = SystemClock.uptimeMillis() + WAIT_MS;
        while (isAlive(pid)) {
            if (SystemClock.uptimeMillis() >= end) {
                return false;
            }
            SystemClock.sleep(STEP_MS);
        }
        return true;
    }

    private static boolean isAlive(int pid) {
        if (pid <= 0) {
            return false;
        }
        try {
            Os.kill(pid, 0);
            return true;
        } catch (ErrnoException e) {
            return e.errno != OsConstants.ESRCH;
        }
    }
}
