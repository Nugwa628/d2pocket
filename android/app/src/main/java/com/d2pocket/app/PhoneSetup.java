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
    // While a mod is being added, the server's and the folder's; the folder is never MOD_WAITING.
    static final String MOD_WAITING = "modwaiting";
    static final String MOD_COPYING = "modcopying";
    static final String MOD_FOUND = "modfound";  // all is there: modIncoming has the words, and the name to suggest
    static final String MOD_WINDOWS = "modwindows";
    static final String MOD_NOT_YET = "modnotyet";
    static final String MOD_NONE = "modnone";

    /** mayStart's choice for Diablo II, in start.next too; a mod is named by its id. */
    static final String DIABLO_2 = "-";

    /** The first ones of folderFiles are needed; the videos after them are not. */
    static final int NEEDED_FILES = 9;
    static final int MAX_CHARACTER_BYTES = 1 << 20;

    static class Status {
        String state;
        boolean mod;  // the server's task is to take a mod; false for the folder, whose job knows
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

    /** What modJudge says; the numbers are entries of the list that folderLook got. */
    static final class Judged {
        static final String OVER = "over";        // the run is over, or its status says what went wrong
        static final String READ_INI = "ini";     // read the text of this entry and ask again
        static final String COMPARE = "compare";  // compare the ends of these files and ask again
        static final String COPY = "copy";        // folderBegin(run, true) comes next
        static final String REFUSED = "refused";  // the status has the reason

        String ask;
        int entry;
        int[] entries;  // of COMPARE, with the length and the CRC-32 of the end of each
        int[] tails;
        long[] crcs;
    }

    /** Diablo II (id "") or a mod. */
    static final class Game {
        String id;
        String name;
        boolean installed;  // false: its files are missing, and only the characters are left
        int characters;
        boolean stash;      // a shared stash is beside them
        long bytes;
        String size;        // "168 MB"
        String patchSha;
        boolean starting;   // it did not reach its menu last time
        boolean playedLast;
    }

    /** The mod that came in and waits for its name. */
    static final class Incoming {
        static final String NONE = "none";
        static final String COMING = "coming";  // not all is there yet
        static final String FOUND = "found";
        static final String ADDING = "adding";  // as FOUND, but the player has said yes: no Cancel any more

        String state;
        String name;   // the suggestion
        String title;
        String text;   // lines with \n between them, as in note
        String note;
    }

    static final class Added {
        boolean ok;
        String id;
        String text;  // what went wrong
    }

    /** What moved.ini says of a mod that characters of the separate app can belong to. */
    static final class MoveSummary {
        String id;
        int moved;      // 0: nothing was ever brought over
        int opened;     // of these; nothing here is enough for the all-clear
        List<String> toOpen = new ArrayList<>();
    }

    /** A character of the separate app. */
    static final class MoveCharacter {
        String name;
        String state;     // CharacterMove::State: "works", "notopened", ...
        boolean mapLost;
        boolean offered;  // it can be brought over
        long savedThere;  // seconds since 1970; 0: not known, or there is none
        long savedHere;
    }

    static final class MoveLook {
        boolean mayGo;  // the all-clear
        List<MoveCharacter> characters = new ArrayList<>();
    }

    static final String MOVE_OK = "ok";
    static final String MOVE_BROKEN = "broken";
    static final String MOVE_OTHER_PATCH = "otherpatch";
    static final String MOVE_NO_CHARACTERS = "nocharacters";
    static final String MOVE_WHOLE = "whole";
    static final String MOVE_WITHOUT_MAP = "withoutmap";
    static final String MOVE_EXISTS = "exists";
    static final String MOVE_REFUSED = "refused";
    static final String MOVE_NO_SPACE = "nospace";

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
            status.mod = json.getBoolean("mod");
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

    /** mod: it starts with the task to take a mod; setTask changes it. */
    static synchronized void startServer(String dataDir, String sharedDir, boolean mod) {
        start(dataDir, sharedDir, mod);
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

    private static native boolean start(String dataDir, String sharedDir, boolean mod);

    private static native void askToStop();

    private static native void stop();

    static native void setForeground(boolean foreground);

    static native void cancel();

    static native void sendAgain();

    /** Changes what the running server takes; status().mod says when it has. Nothing while a file is coming in. */
    static native void setTask(boolean mod);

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

    /** The answer to FOREIGN_PATCH that this run goes on as if the folder had no patch. */
    static native boolean folderKeepPatch(int run);

    static native int folderNext(int run);

    /** Takes the descriptor over and closes it in every case. */
    static native boolean folderCopy(int run, int file, int fd);

    /** After folderCopy, when the file has changed since it was listed: what came in goes. True: the copy goes on. */
    static native boolean folderChanged(int run, int file);

    static native void folderCantOpen(int run, int file);

    static native void folderCancel(int run);

    static native void folderEnd();

    static native String folderImport(int run, String saveDir, String backupDir, String name, String[] types,
            byte[][] data, boolean replace);

    private static native byte[] folderStatusJson();

    private static native byte[] folderSavesJson(int run);

    // ---- a mod from the phone: a run of its own, on FolderJob's thread ----

    /**
     * Starts a run for a mod, as folderStart does for the originals. The calls after it, in this order: folderLook,
     * modJudge until it says COPY, folderFiles, folderBegin(run, true), then folderNext and folderCopy to the end. A
     * single file is a list of one entry with dir "" and depth 0.
     */
    static native int folderStartMod(String dataDir, String sharedDir);

    /**
     * folder: the name of the picked one, "" for a single file. iniEntry and ini: what READ_INI asked for, in every
     * round after it, with no bytes when it can't be read; -1 and null before. same: the entries whose ends were the
     * same, of all rounds.
     */
    static Judged modJudge(int run, String folder, int iniEntry, byte[] ini, int[] same) {
        try {
            JSONObject json = new JSONObject(text(modJudgeJson(run, folder, iniEntry, ini, same)));
            Judged judged = new Judged();
            judged.ask = json.getString("ask");
            judged.entry = json.optInt("entry", -1);
            JSONArray files = json.optJSONArray("files");
            int count = files == null ? 0 : files.length();
            judged.entries = new int[count];
            judged.tails = new int[count];
            judged.crcs = new long[count];
            for (int i = 0; i < count; i++) {
                judged.entries[i] = files.getJSONObject(i).getInt("entry");
                judged.tails[i] = files.getJSONObject(i).getInt("tail");
                judged.crcs[i] = files.getJSONObject(i).getLong("crc");
            }
            return judged;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static native byte[] modJudgeJson(int run, String folder, int iniEntry, byte[] ini, int[] same);

    // ---- the mods on the phone ----
    // dataDir and sharedDir are AppSupport's. All but mayStart are for the process that holds OpenLock. Those that can
    // take long, and wait for a folder job's or another call's write, are not for the UI thread: they say "a worker".

    /** A worker, once when the setup opens: before games, the server and a folder job. Ends what was cut off. */
    static native void modTidy(String dataDir, String sharedDir);

    /** After modTidy: what to tell of saves that could not be completed. Empty, as nearly always, for none. */
    static String keptSaves(String dataDir, String sharedDir) {
        return text(keptSavesBytes(dataDir, sharedDir));
    }

    private static native byte[] keptSavesBytes(String dataDir, String sharedDir);

    /** A worker: the player has seen it, so it is not told again. */
    static native void keptSavesSeen(String dataDir, String sharedDir);

    /** A worker, after a character was not taken: why, and what helps. Empty when it was something else. */
    static String savesProblem(String saveDir, String id, String name) {
        return text(savesProblemBytes(saveDir, id, name));
    }

    private static native byte[] savesProblemBytes(String saveDir, String id, String name);

    /** A worker, before a character is replaced: that another phone may keep a newer one, and of a Hardcore one's death. save: the new .d2s. Empty for nothing. */
    static String beforeReplace(String dataDir, String sharedDir, String id, String name, byte[] save) {
        return text(beforeReplaceBytes(dataDir, sharedDir, id, name, save));
    }

    private static native byte[] beforeReplaceBytes(String dataDir, String sharedDir, String id, String name, byte[] save);

    static native String gameSaveDir(String dataDir, String sharedDir, String id);

    /** Diablo II first, then the mods by name. Opens every archive: when a page opens, not at each drawing. */
    static List<Game> games(String dataDir, String sharedDir) {
        List<Game> games = new ArrayList<>();
        try {
            JSONArray json = new JSONArray(text(gamesJson(dataDir, sharedDir)));
            for (int i = 0; i < json.length(); i++) {
                JSONObject one = json.getJSONObject(i);
                Game game = new Game();
                game.id = one.getString("id");
                game.name = one.getString("name");
                game.installed = one.getBoolean("installed");
                game.characters = one.getInt("characters");
                game.stash = one.getBoolean("stash");
                game.bytes = one.getLong("bytes");
                game.size = one.getString("size");
                game.patchSha = one.getString("patchSha");
                game.starting = one.getBoolean("starting");
                game.playedLast = one.getBoolean("playedLast");
                games.add(game);
            }
            return games;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static native byte[] gamesJson(String dataDir, String sharedDir);

    /**
     * Whether the game may start with this choice: DIABLO_2, an id, or null when nobody has chosen, which is enough
     * only without a mod. Any thread, and in the game's process; hasAllFiles is another question.
     */
    static native boolean mayStart(String dataDir, String sharedDir, String choice);

    static Incoming modIncoming(String dataDir, String sharedDir) {
        try {
            JSONObject json = new JSONObject(text(modIncomingJson(dataDir, sharedDir)));
            Incoming incoming = new Incoming();
            incoming.state = json.getString("state");
            incoming.name = json.getString("name");
            incoming.title = json.getString("title");
            incoming.text = json.getString("text");
            incoming.note = json.getString("note");
            return incoming;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static native byte[] modIncomingJson(String dataDir, String sharedDir);

    /** What is wrong with a name for a new mod; "" for nothing. Quick enough to ask at each letter. */
    static String modNameProblem(String dataDir, String sharedDir, String name) {
        return text(modNameProblemText(dataDir, sharedDir, name));
    }

    private static native byte[] modNameProblemText(String dataDir, String sharedDir, String name);

    /** A worker: "Add mod". The server may run on, and has the task of the originals after it. */
    static Added modAdd(String dataDir, String sharedDir, String name) {
        try {
            JSONObject json = new JSONObject(text(modAddJson(dataDir, sharedDir, name)));
            Added added = new Added();
            added.ok = json.getString("result").equals("ok");
            added.id = json.getString("id");
            added.text = json.getString("text");
            return added;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static native byte[] modAddJson(String dataDir, String sharedDir, String name);

    /** A worker: Cancel on "Mod found", with the server as in modAdd. False: it was not there to be cancelled. */
    static native boolean modDrop(String dataDir, String sharedDir);

    /** What goes with a mod. */
    static final class Loss {
        String loss;     // "3 characters and a shared stash with 212 items", or empty
        String problem;  // why it can't be removed or backed up now, or empty
    }

    /** A worker. */
    static Loss modLoss(String dataDir, String sharedDir, String id) {
        try {
            JSONObject json = new JSONObject(text(modLossJson(dataDir, sharedDir, id)));
            Loss loss = new Loss();
            loss.loss = json.getString("loss");
            loss.problem = json.getString("problem");
            return loss;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static native byte[] modLossJson(String dataDir, String sharedDir, String id);

    /** A worker, with the server and any folder job stopped before. False: some of it could not be removed. */
    static native boolean modRemove(String dataDir, String sharedDir, String id);

    /**
     * A worker, with the server and any folder job stopped before: writes the zip of all of a game's characters and its
     * shared stash, id "" for Diablo II. fd stays the caller's to close.
     */
    static Backup backUp(String dataDir, String sharedDir, String id, int fd) {
        try {
            JSONObject json = new JSONObject(text(backUpJson(dataDir, sharedDir, id, fd)));
            Backup backup = new Backup();
            backup.problem = json.optString("problem", null);
            if (backup.problem == null) {
                backup.size = json.getLong("size");
                backup.crc = json.getLong("crc");
                backup.stashDamaged = json.getBoolean("stashDamaged");
            }
            return backup;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    static final class Backup {
        String problem;  // null: it was written; else why not, or empty when the file could not be written
        long size;
        long crc;        // CRC-32
        boolean stashDamaged;
    }

    private static native byte[] backUpJson(String dataDir, String sharedDir, String id, int fd);

    // ---- characters from the separate app, into an installed mod ----
    // Workers, one at a time, with the server and any folder job stopped before.

    /** Of each installed mod that they can belong to. */
    static List<MoveSummary> moveSummaries(String dataDir, String sharedDir) {
        List<MoveSummary> all = new ArrayList<>();
        try {
            JSONArray json = new JSONArray(text(moveSummariesJson(dataDir, sharedDir)));
            for (int i = 0; i < json.length(); i++) {
                MoveSummary one = new MoveSummary();
                one.id = json.getJSONObject(i).getString("id");
                one.moved = json.getJSONObject(i).getInt("moved");
                one.opened = json.getJSONObject(i).getInt("opened");
                JSONArray names = json.getJSONObject(i).getJSONArray("toOpen");
                for (int k = 0; k < names.length(); k++) {
                    one.toOpen.add(names.getString(k));
                }
                all.add(one);
            }
            return all;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static native byte[] moveSummariesJson(String dataDir, String sharedDir);

    /**
     * Takes in the zip that the app of this package handed over: MOVE_OK, or why not, and then there is none. The calls
     * below are for what was taken in last, until moveEnd. fd stays the caller's to close.
     */
    static native String moveRead(String dataDir, String sharedDir, String id, String app, int fd);

    static MoveLook moveLook() {
        try {
            JSONObject json = new JSONObject(text(moveLookJson()));
            MoveLook look = new MoveLook();
            look.mayGo = json.getBoolean("mayGo");
            JSONArray all = json.getJSONArray("characters");
            for (int i = 0; i < all.length(); i++) {
                JSONObject from = all.getJSONObject(i);
                MoveCharacter one = new MoveCharacter();
                one.name = from.getString("name");
                one.state = from.getString("state");
                one.mapLost = from.getBoolean("mapLost");
                one.offered = from.getBoolean("offered");
                one.savedThere = from.getLong("savedThere");
                one.savedHere = from.getLong("savedHere");
                look.characters.add(one);
            }
            return look;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static native byte[] moveLookJson();

    /** MOVE_WHOLE or another word; after MOVE_EXISTS it comes again with replace, or moveKeep. */
    static native String moveBring(String name, boolean replace);

    /** The .d2s that moveBring would bring. */
    static native byte[] moveSave(String name);

    /** False: it could not be noted. */
    static native boolean moveKeep(String name);

    /** Not a worker's: lets go of the zip. */
    static native void moveEnd();

    private static String text(byte[] utf8) {
        return new String(utf8, StandardCharsets.UTF_8);
    }
}
