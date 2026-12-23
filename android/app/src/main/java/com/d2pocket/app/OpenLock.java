package com.d2pocket.app;

import android.content.Context;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;

/** Held by the game or the setup screen while open, as both use the game's files; it goes with the process. */
final class OpenLock {
    private static FileLock sLock;

    private OpenLock() {
    }

    /** False when the other one is open. Fine to call again while holding it. */
    static boolean tryHold(Context context) {
        // Closing any channel on this file would drop the lock, so a second one is never opened.
        if (sLock != null) {
            return true;
        }
        try {
            FileChannel channel = new RandomAccessFile(new File(context.getFilesDir(), "open.lock"), "rw").getChannel();
            sLock = channel.tryLock();
            if (sLock == null) {
                channel.close();
            }
            return sLock != null;
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }

    static void release() {
        if (sLock == null) {
            return;
        }
        try {
            sLock.channel().close();
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
        sLock = null;
    }
}
