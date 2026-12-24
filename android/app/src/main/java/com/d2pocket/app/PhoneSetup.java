package com.d2pocket.app;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** The setup in libmain.so (PhoneSetupJni.cpp). From the UI thread, the folder's calls from FolderJob's thread too. */
final class PhoneSetup {
    static final String STOPPED = "stopped";
    static final String NO_NETWORK = "nonetwork";
    static final String WAITING = "waiting";
    static final String COPYING = "copying";
    static final String READY = "ready";
    static final String LOCKED = "locked";
    static final String FOREIGN_PATCH = "foreignpatch";  // waits for the player's yes: on the PC, or here for a folder
    // The folder's own; it has copying, ready, missing, nospace and badfile too.
    static final String LOOKING = "looking";
    static final String FOUND = "found";
    static final String MISSING = "missing";
    static final String NO_GAME = "nogame";
    static final String INSTALLER = "installer";
    static final String NO_SPACE = "nospace";
    static final String BAD_FILE = "badfile";
    static final String UNREADABLE = "unreadable";

    /** The first ones of folderFiles are needed; the videos after them are not. */
    static final int NEEDED_FILES = 9;
    static final int MAX_CHARACTER_BYTES = 1 << 20;

    static class Status {
        String state;
        boolean haveAll;
        String title;
        String text;
        String note;
        String[] steps;
        String address;
        String pin;
        String current;
        String progress;
        int done;
        int count;
        long bytes;
        long totalBytes;
    }

    static final class FolderStatus extends Status {
        boolean canCopy;
        boolean canKeepPatch;  // the phone has a whole one, also not the original, which can stay
        boolean keptPatch;  // the folder's patch is not the original, and the phone kept its own
        long copyBytes;
        int copyCount;
        long videoBytes;
        long folderBytes;
    }

    /** A character in the folder; the entries are indexes into what folderLook got. */
    static final class FolderSave {
        String name;
        String[] types;
        int[] entries;
    }

    private enum Server { OFF, RUNNING, STOPPING }

    private static volatile Server sServer = Server.OFF;

    private PhoneSetup() {
    }

    /** The libraries D2PocketActivity.getLibraries names. SDL itself is not set up: nothing here uses it. */
    static void loadLibraries() {
        System.loadLibrary("SDL3");
        System.loadLibrary("main");
    }

    static Status status() {
        try {
            JSONObject json = new JSONObject(new String(statusJson(), StandardCharsets.UTF_8));
            Status status = new Status();
            read(json, status);
            JSONArray steps = json.getJSONArray("steps");
            status.steps = new String[steps.length()];
            for (int i = 0; i < status.steps.length; i++) {
                status.steps[i] = steps.getString(i);
            }
            status.address = json.getString("address");
            status.pin = json.getString("pin");
            return status;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    static FolderStatus folderStatus() {
        try {
            JSONObject json = new JSONObject(new String(folderStatusJson(), StandardCharsets.UTF_8));
            FolderStatus status = new FolderStatus();
            read(json, status);
            status.canCopy = json.getBoolean("canCopy");
            status.canKeepPatch = json.getBoolean("canKeepPatch");
            status.keptPatch = json.getBoolean("keptPatch");
            status.copyBytes = json.getLong("copyBytes");
            status.copyCount = json.getInt("copyCount");
            status.videoBytes = json.getLong("videoBytes");
            status.folderBytes = json.getLong("folderBytes");
            return status;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static void read(JSONObject json, Status status) throws JSONException {
        status.state = json.getString("state");
        status.haveAll = json.getBoolean("haveAll");
        status.title = json.getString("title");
        status.text = json.getString("text");
        status.note = json.getString("note");
        status.current = json.getString("current");
        status.progress = json.getString("progress");
        status.done = json.getInt("done");
        status.count = json.getInt("count");
        status.bytes = json.getLong("bytes");
        status.totalBytes = json.getLong("totalBytes");
    }

    static List<FolderSave> folderSaves(int run) {
        List<FolderSave> saves = new ArrayList<>();
        byte[] text = folderSavesJson(run);
        if (text.length == 0) {
            return saves;  // the run is over
        }
        try {
            JSONArray json = new JSONArray(new String(text, StandardCharsets.UTF_8));
            for (int i = 0; i < json.length(); i++) {
                FolderSave save = new FolderSave();
                save.name = json.getJSONObject(i).getString("name");
                JSONArray files = json.getJSONObject(i).getJSONArray("files");
                save.types = new String[files.length()];
                save.entries = new int[files.length()];
                for (int k = 0; k < save.types.length; k++) {
                    save.types[k] = files.getJSONObject(k).getString("type");
                    save.entries[k] = files.getJSONObject(k).getInt("entry");
                }
                saves.add(save);
            }
            return saves;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    static synchronized void startServer(String dataDir, String saveDir, String backupDir) {
        start(dataDir, saveDir, backupDir);
        sServer = Server.RUNNING;
    }

    /** From the UI thread, at once. The server may still finish what it is at: stopAndWait waits for that. */
    static void stopSoon() {
        if (sServer == Server.RUNNING) {
            sServer = Server.STOPPING;
            askToStop();
        }
    }

    static boolean isStopping() {
        return sServer == Server.STOPPING;
    }

    /** From any thread. Only for a server that was asked to stop: by now there can be a new one. */
    static synchronized void stopAndWait() {
        if (sServer == Server.STOPPING) {
            stop();
            sServer = Server.OFF;
        }
    }

    private static native boolean start(String dataDir, String saveDir, String backupDir);

    private static native void askToStop();

    private static native void stop();

    static native void setForeground(boolean foreground);

    static native void cancel();

    static native void sendAgain();

    static native boolean hasAllFiles(String dataDir);

    private static native byte[] statusJson();

    // ---- the folder on the phone: a call with a run that is over does nothing ----

    static native int folderStart(String dataDir);

    static native boolean folderLook(int run, String[] dirs, int[] depths, String[] names, long[] sizes,
            long[] modified, boolean unread);

    static native void folderUnreadable(int run);

    static native int[] folderFiles(int run);

    static native boolean folderSetSize(int run, int file, long size);

    static native boolean folderBegin(int run, boolean videos);

    /** The player's yes to a patch that is not the original; folderBegin comes after it. */
    static native boolean folderAcceptPatch(int run);

    /** The other answer: this run goes on as if the folder had no patch. */
    static native boolean folderKeepPatch(int run);

    static native int folderNext(int run);

    /** Takes the descriptor over and closes it in every case. */
    static native boolean folderCopy(int run, int file, int fd);

    static native void folderCantOpen(int run, int file);

    static native void folderCancel(int run);

    static native void folderEnd();

    static native String folderImport(int run, String saveDir, String backupDir, String name, String[] types,
            byte[][] data, boolean replace);

    private static native byte[] folderStatusJson();

    private static native byte[] folderSavesJson(int run);
}
