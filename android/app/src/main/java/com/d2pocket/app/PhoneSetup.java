package com.d2pocket.app;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** The setup server in libmain.so (PhoneSetup.h, PhoneSetupJni.cpp). Called from the UI thread only. */
final class PhoneSetup {
    static final String STOPPED = "stopped";
    static final String NO_NETWORK = "nonetwork";
    static final String WAITING = "waiting";
    static final String COPYING = "copying";
    static final String READY = "ready";
    static final String LOCKED = "locked";

    static final class Status {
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

    static final class GameFile {
        String name;
        boolean optional;
        String state;

        boolean isWhole() {
            return state.equals("whole");
        }

        boolean isDamaged() {
            return state.equals("damaged");
        }
    }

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
            status.state = json.getString("state");
            status.haveAll = json.getBoolean("haveAll");
            status.title = json.getString("title");
            status.text = json.getString("text");
            status.note = json.getString("note");
            JSONArray steps = json.getJSONArray("steps");
            status.steps = new String[steps.length()];
            for (int i = 0; i < status.steps.length; i++) {
                status.steps[i] = steps.getString(i);
            }
            status.address = json.getString("address");
            status.pin = json.getString("pin");
            status.current = json.getString("current");
            status.progress = json.getString("progress");
            status.done = json.getInt("done");
            status.count = json.getInt("count");
            status.bytes = json.getLong("bytes");
            status.totalBytes = json.getLong("totalBytes");
            return status;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    static List<GameFile> checkFiles(String dataDir) {
        try {
            JSONArray json = new JSONArray(new String(checkFilesJson(dataDir), StandardCharsets.UTF_8));
            List<GameFile> files = new ArrayList<>();
            for (int i = 0; i < json.length(); i++) {
                JSONObject entry = json.getJSONObject(i);
                GameFile file = new GameFile();
                file.name = entry.getString("file");
                file.optional = entry.getBoolean("optional");
                file.state = entry.getString("state");
                files.add(file);
            }
            return files;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    static native boolean start(String dataDir, String saveDir, String backupDir);

    static native void stop();

    static native void setForeground(boolean foreground);

    static native void cancel();

    static native void sendAgain();

    static native boolean hasAllFiles(String dataDir);

    private static native byte[] statusJson();

    private static native byte[] checkFilesJson(String dataDir);
}
