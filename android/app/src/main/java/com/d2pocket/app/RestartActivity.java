package com.d2pocket.app;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;

/** Starts the game again once its old process is gone: only then are the game's files free. */
public class RestartActivity extends Activity {
    static final String EXTRA_PID = "com.d2pocket.app.PID";

    private static final int WAIT_MS = 3000;
    private static final int STEP_MS = 20;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Intent game = new Intent(this, D2PocketActivity.class).putExtras(getIntent());
        game.removeExtra(EXTRA_PID);
        if (!waitForEnd(getIntent().getIntExtra(EXTRA_PID, 0))) {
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
