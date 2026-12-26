package com.d2pocket.app;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.UriPermission;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.os.OperationCanceledException;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * Copies the game and its characters, or a mod, from what the player chose on the phone. One at a time; it lives in the
 * process, so the screen may come and go. The UI thread makes every call and owns the fields; a thread of its own does
 * what can wait.
 */
final class FolderJob {
    /** FILES goes by PhoneSetup.folderStatus; the others come after it. */
    enum Step { OWN_FOLDER, FILES, CHARACTERS, BRINGING, REPLACE, DONE }

    enum Outcome { ADDED, REPLACED, SKIPPED, REFUSED, TOO_LARGE, UNREADABLE, NO_SPACE, FAILED }

    /** What was cut off, to go on with after the app was closed. Only as good as the right to read the folder. */
    static final class Record {
        final Uri tree;
        final String folder;
        final boolean videos;
        final boolean filesDone;  // only the characters are left
        final boolean foreignPatch;
        final boolean keepPatch;
        final String keptPatch;
        final boolean mod;     // it is a mod that comes in
        final boolean single;  // tree is the address of one file
        final boolean addMod;  // the folder's patch comes in as a mod once the originals are here

        Record(Uri tree, String folder, boolean videos, boolean filesDone, boolean foreignPatch, boolean keepPatch,
                String keptPatch, boolean mod, boolean single, boolean addMod) {
            this.tree = tree;
            this.folder = folder;
            this.videos = videos;
            this.filesDone = filesDone;
            this.foreignPatch = foreignPatch;
            this.keepPatch = keepPatch;
            this.keptPatch = keptPatch;
            this.mod = mod;
            this.single = single;
            this.addMod = addMod;
        }
    }

    private static final long SLOW_MS = 10000;
    private static final int MAX_INI_BYTES = 1 << 20;

    private static FolderJob sCurrent;
    private static Record sRecord;
    private static boolean sRecordRead;

    private final Context mContext;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final CancellationSignal mSignal = new CancellationSignal();
    private final Uri mTree;
    private final FolderSource mSource;
    private final boolean mMod;
    private final boolean mSingle;

    private int mRun;
    private Step mStep = Step.FILES;
    private boolean mBusy;
    private long mBusySince;
    private String mFolder;
    private boolean mVideos;
    private boolean mCopying;  // the player said yes to copying
    private boolean mOnlyCharacters;
    private boolean mSureOfAll;
    private boolean mForeignPatch;    // the folder's is not the game's, and the player was asked
    private boolean mKeepPatch;       // the answer was to keep the phone's
    private boolean mAddMod;          // or to add the folder's as a mod, after the originals
    private String mKeptPatch = "";   // the words about the phone's own patch, when it stayed
    private String mProblem = "";     // why the phone takes no characters now, and what helps
    private List<String> mElsewhere = new ArrayList<>();
    private List<FolderSource.Entry> mEntries;
    private int[] mFiles;
    private List<PhoneSetup.FolderSave> mSaves = new ArrayList<>();
    private int mNextSave;
    private volatile String mNote = "";  // what to know before that one is replaced
    private final List<String> mNames = new ArrayList<>();
    private final List<Outcome> mOutcomes = new ArrayList<>();

    private FolderJob(Context context, Uri tree, boolean mod, boolean single) {
        mContext = context.getApplicationContext();
        mTree = tree;
        mMod = mod;
        mSingle = single;
        mVideos = mod;  // all that is the mod's
        mSource = new FolderSource(mContext, tree, single);
        mFolder = mSource.shortName();
    }

    static FolderJob current() {
        return sCurrent;
    }

    // ---- starting and ending ----

    static void choose(Context context, Uri tree) {
        write(context, null);
        start(context, new FolderJob(context, tree, false, false));
    }

    /** A mod's folder, or its patch_d2.mpq alone when single is set. Replaces the job there is, as choose does. */
    static void chooseMod(Context context, Uri picked, boolean single) {
        write(context, null);
        start(context, new FolderJob(context, picked, true, single));
    }

    /** Whether this job brings a mod in: then the states MOD_* are its own, and ModPages shows how it ended. */
    boolean isMod() {
        return mMod;
    }

    /** Whether the player chose one file, and no folder. */
    boolean isSingle() {
        return mSingle;
    }

    static void goOn(Context context) {
        Record record = record(context);
        FolderJob job = new FolderJob(context, record.tree, record.mod, record.single);
        job.mFolder = record.folder;
        job.mVideos = record.videos;
        job.mForeignPatch = record.foreignPatch;
        job.mKeepPatch = record.keepPatch;
        job.mKeptPatch = record.keptPatch;
        job.mAddMod = record.addMod;
        job.mCopying = true;
        start(context, job);
    }

    /** The same folder once more, as far as the player had said yes. */
    void again() {
        FolderJob job = new FolderJob(mContext, mTree, mMod, mSingle);
        job.mFolder = mFolder;
        job.mVideos = mVideos;
        job.mCopying = mCopying;
        job.mForeignPatch = mForeignPatch;
        job.mKeepPatch = mKeepPatch;
        job.mKeptPatch = mKeptPatch;
        job.mAddMod = mAddMod;
        start(mContext, job);
    }

    /** The only way a job starts: the PC's server and a folder must never write the same files. */
    private static void start(Context context, FolderJob job) {
        if (!OpenLock.tryHold(context)) {
            throw new IllegalStateException("the game is open");
        }
        PhoneSetup.stopSoon();
        if (sCurrent != null) {
            sCurrent.stop();
        }
        sCurrent = job;
        releaseGrants(context);
        // One file of the app's own can be meant: a mod's patch that lies among the originals.
        if (!job.mSingle && FolderSource.isOwn(job.mTree, context.getPackageName())) {
            job.mStep = Step.OWN_FOLDER;
            return;
        }
        job.mRun = job.mMod ? PhoneSetup.folderStartMod(AppSupport.dataDir(context), AppSupport.sharedDir(context))
                : PhoneSetup.folderStart(AppSupport.dataDir(context));
        Record record = record(context);
        boolean filesDone = record != null && record.filesDone;
        if (job.mCopying && !filesDone) {
            job.writeRecord(false);
        }
        job.work(() -> {
            PhoneSetup.stopAndWait();
            job.mSignal.throwIfCanceled();
            job.look(filesDone);
        });
    }

    /** Drops the job at once, whatever its thread still waits for; the record stays for going on. */
    static void end(Context context) {
        if (sCurrent != null) {
            sCurrent.stop();
            sCurrent = null;
        }
        releaseGrants(context);
    }

    private void stop() {
        mSignal.cancel();
        if (mStep != Step.OWN_FOLDER) {
            PhoneSetup.folderCancel(mRun);
        }
    }

    // ---- what the screen shows ----

    Step step() {
        return mStep;
    }

    /** True while the thread works: the state can still change without the player. */
    boolean isBusy() {
        return mBusy;
    }

    boolean isSlow() {
        return SystemClock.elapsedRealtime() - mBusySince > SLOW_MS;
    }

    String folder() {
        return mFolder;
    }

    List<String> characters() {
        List<String> names = new ArrayList<>();
        for (PhoneSetup.FolderSave save : mSaves) {
            names.add(save.name);
        }
        return names;
    }

    /** The one the phone has too. */
    String asked() {
        return mSaves.get(mNextSave).name;
    }

    String beforeReplace() {
        return mNote;
    }

    List<String> doneNames() {
        return mNames;
    }

    List<Outcome> outcomes() {
        return mOutcomes;
    }

    /** The characters that are still only in the folder. */
    List<String> leftBehind() {
        List<String> names = characters();
        for (int i = 0; i < mNames.size(); i++) {
            if (mOutcomes.get(i) == Outcome.ADDED || mOutcomes.get(i) == Outcome.REPLACED) {
                names.remove(mNames.get(i));
            }
        }
        return names;
    }

    /** Characters in other places in the folder, which nobody was asked about. */
    List<String> elsewhere() {
        return mElsewhere;
    }

    /** The words below what was done: about the phone's own patch, and why characters were not taken. */
    String keptPatch() {
        return mProblem.isEmpty() || mKeptPatch.isEmpty() ? mKeptPatch + mProblem : mProblem + "\n" + mKeptPatch;
    }

    /** False when there may be more in the folder than was seen, or its patch is not the game's own. */
    boolean canFolderGo() {
        return mSureOfAll && mElsewhere.isEmpty() && !mForeignPatch && mKeptPatch.isEmpty() && mSource.isOnStorage();
    }

    /** The name of the folder the game files lie in: the chosen one, or one in it. */
    String gameFolder() {
        for (int file : mFiles) {
            String dir = file < 0 ? "" : mEntries.get(file).dir;
            if (!dir.isEmpty()) {
                return dir.substring(dir.lastIndexOf('/') + 1);
            }
        }
        return mFolder;
    }

    // ---- what the player says ----

    void copy(boolean videos) {
        if (mBusy) {
            return;
        }
        mVideos = videos;
        mCopying = true;
        writeRecord(false);
        work(this::copyFiles);
    }

    /** The folder's patch becomes a mod. What else the originals lack comes first, or it would go into the mod. */
    void addAsMod() {
        if (mBusy) {
            return;
        }
        mCopying = true;
        mForeignPatch = true;
        mKeepPatch = false;
        mAddMod = true;
        writeRecord(false);
        work(this::copyFiles);
    }

    void keepPatch() {
        if (mBusy) {
            return;
        }
        mForeignPatch = true;
        mKeepPatch = true;
        if (mCopying) {
            writeRecord(false);
        }
        work(() -> {
            PhoneSetup.folderKeepPatch(mRun);
            tell(() -> looked(false));
        });
    }

    void bringCharacters() {
        mStep = Step.BRINGING;
        work(() -> bringOver(0, false));
    }

    /** False when characters are all the folder has: then nothing comes after them. */
    boolean declineCharacters() {
        write(mContext, null);
        mStep = Step.DONE;
        return !mOnlyCharacters;
    }

    void answerReplace(boolean replace) {
        mStep = Step.BRINGING;
        int save = mNextSave;
        if (replace) {
            work(() -> bringOver(save, true));
        } else {
            addOutcome(Outcome.SKIPPED);
            work(() -> bringOver(save + 1, false));
        }
    }

    /** The rest stays in the folder, and the record with it. One that is being saved can still come in. */
    void stopBringing() {
        mSignal.cancel();
        PhoneSetup.folderCancel(mRun);
        mBusy = false;
        mStep = Step.DONE;
    }

    // ---- the thread ----

    private void work(Runnable work) {
        mBusy = true;
        mBusySince = SystemClock.elapsedRealtime();
        new Thread(() -> {
            try {
                work.run();
            } catch (OperationCanceledException e) {
                // The job was dropped, and so is what its thread had to say.
            }
        }, "folder").start();
    }

    private void tell(Runnable news) {
        tellAnyway(() -> {
            if (!mSignal.isCanceled()) {
                news.run();
            }
        });
    }

    private void tellAnyway(Runnable news) {
        mHandler.post(() -> {
            if (sCurrent == this) {
                news.run();
            }
        });
    }

    private void look(boolean filesDone) {
        FolderSource.Listing listing;
        String folder;
        try {
            String name = mSource.name(mSignal);
            folder = mSingle ? "" : name;
            tell(() -> mFolder = name);
            listing = mSource.list(mSignal);
        } catch (IOException e) {
            PhoneSetup.folderUnreadable(mRun);
            tell(this::filesSettled);
            return;
        }
        List<FolderSource.Entry> entries = listing.files;
        if (mMod) {
            for (String dir : listing.deeper) {
                entries.add(new FolderSource.Entry("", dir, 0, "", 0, 0));
            }
        }
        int count = entries.size();
        String[] dirs = new String[count];
        int[] depths = new int[count];
        String[] names = new String[count];
        long[] sizes = new long[count];
        long[] modified = new long[count];
        for (int i = 0; i < count; i++) {
            FolderSource.Entry entry = entries.get(i);
            dirs[i] = entry.dir;
            depths[i] = entry.depth;
            names[i] = entry.name;
            // The archives of a mod are compared with the originals, so their sizes have to be known.
            boolean ask = mMod && entry.size <= 0 && entry.name.toLowerCase(Locale.ROOT).endsWith(".mpq");
            sizes[i] = ask ? mSource.findSize(entry, mSignal) : entry.size;
            modified[i] = entry.modified;
        }
        if (!PhoneSetup.folderLook(mRun, dirs, depths, names, sizes, modified, listing.unread)) {
            return;
        }
        if (mMod) {
            judge(folder, entries, sizes);
            return;
        }
        int[] files = PhoneSetup.folderFiles(mRun);
        for (int file = 0; file < files.length; file++) {
            if (files[file] < 0 || sizes[files[file]] > 0) {
                continue;
            }
            long size = mSource.findSize(entries.get(files[file]), mSignal);
            mSignal.throwIfCanceled();
            if (size == 0 && file < PhoneSetup.NEEDED_FILES) {
                PhoneSetup.folderUnreadable(mRun);
                break;
            }
            PhoneSetup.folderSetSize(mRun, file, size);
        }
        List<PhoneSetup.FolderSave> saves = PhoneSetup.folderSaves(mRun);
        List<String> elsewhere = findElsewhere(entries, saves);
        if (mKeepPatch && PhoneSetup.folderStatus().canKeepPatch) {
            PhoneSetup.folderKeepPatch(mRun);
        }
        tell(() -> {
            mEntries = entries;
            mFiles = files;
            mSaves = saves;
            mSureOfAll = !listing.unread && !listing.cut;
            mElsewhere = elsewhere;
            looked(filesDone);
        });
    }

    /** Goes on with the archives that belong to the mod, once it is clear which those are. */
    private void judge(String folder, List<FolderSource.Entry> entries, long[] sizes) {
        int ini = -1;
        byte[] text = null;
        int[] same = new int[0];
        while (true) {
            PhoneSetup.Judged judged = PhoneSetup.modJudge(mRun, folder, ini, text, same);
            mSignal.throwIfCanceled();
            switch (judged.ask) {
                case PhoneSetup.Judged.READ_INI:
                    ini = judged.entry;
                    text = readIni(entries.get(ini));
                    break;
                case PhoneSetup.Judged.COMPARE:
                    same = compare(judged, entries, sizes, same);
                    break;
                case PhoneSetup.Judged.COPY:
                    int[] files = PhoneSetup.folderFiles(mRun);
                    tell(() -> {
                        mEntries = entries;
                        mFiles = files;
                        mCopying = true;
                        writeRecord(false);
                        work(this::copyFiles);
                    });
                    return;
                default:
                    tell(this::filesSettled);
                    return;
            }
        }
    }

    /** Empty when it can't be read. */
    private byte[] readIni(FolderSource.Entry entry) {
        try {
            byte[] text = mSource.read(entry, MAX_INI_BYTES, mSignal);
            return text != null ? text : new byte[0];
        } catch (IOException e) {
            mSignal.throwIfCanceled();
            return new byte[0];
        }
    }

    /** The entries found the same so far, with those of this round. One that can't be read is not the same. */
    private int[] compare(PhoneSetup.Judged judged, List<FolderSource.Entry> entries, long[] sizes, int[] before) {
        int[] same = Arrays.copyOf(before, before.length + judged.entries.length);
        int count = before.length;
        for (int i = 0; i < judged.entries.length; i++) {
            int entry = judged.entries[i];
            try {
                if (mSource.tailCrc(entries.get(entry), sizes[entry], judged.tails[i], mSignal) == judged.crcs[i]) {
                    same[count++] = entry;
                }
            } catch (IOException e) {
                mSignal.throwIfCanceled();
            }
        }
        return Arrays.copyOf(same, count);
    }

    private void looked(boolean filesDone) {
        PhoneSetup.FolderStatus status = PhoneSetup.folderStatus();
        boolean found = status.state.equals(PhoneSetup.FOUND);
        boolean nothingToAsk = status.copyCount == 0 && status.videoBytes == 0;
        if (found && filesDone && !mSaves.isEmpty()) {
            offerCharacters();
        } else if (found && (mCopying || nothingToAsk)) {
            work(this::copyFiles);
        } else if (mAddMod && status.state.equals(PhoneSetup.FOREIGN_PATCH)) {
            work(this::copyFiles);  // the rest of the originals can still be to come
        } else {
            filesSettled();
        }
    }

    private void copyFiles() {
        if (PhoneSetup.folderBegin(mRun, mVideos)) {
            int file;
            while ((file = PhoneSetup.folderNext(mRun)) >= 0) {
                if (!copyFile(file)) {
                    break;
                }
            }
        }
        tell(this::filesSettled);
    }

    /** False when the run is over. */
    private boolean copyFile(int file) {
        ParcelFileDescriptor source = null;
        int copy;
        try {
            source = mSource.open(mEntries.get(mFiles[file]), mSignal);
            // The provider may drop the file once ours is closed, so that stays open and a second one is given away.
            copy = source.dup().detachFd();
        } catch (IOException e) {
            close(source);
            PhoneSetup.folderCantOpen(mRun, file);
            return true;
        }
        boolean goOn = PhoneSetup.folderCopy(mRun, file, copy);
        close(source);
        if (goOn && mSource.hasChanged(mEntries.get(mFiles[file]), mSignal)) {
            return PhoneSetup.folderChanged(mRun, file);
        }
        return goOn;
    }

    private static void close(ParcelFileDescriptor file) {
        try {
            if (file != null) {
                file.close();
            }
        } catch (IOException e) {
            // Only read from: what was copied has been checked by then.
        }
    }

    /** Each .d2s that is not one of the characters on offer, by name. */
    private static List<String> findElsewhere(List<FolderSource.Entry> entries, List<PhoneSetup.FolderSave> saves) {
        Set<Integer> offered = new HashSet<>();
        for (PhoneSetup.FolderSave save : saves) {
            for (int entry : save.entries) {
                offered.add(entry);
            }
        }
        Set<String> names = new LinkedHashSet<>();
        for (int i = 0; i < entries.size(); i++) {
            String name = entries.get(i).name;
            if (name.toLowerCase(Locale.ROOT).endsWith(".d2s") && !offered.contains(i)) {
                names.add(name.substring(0, name.length() - 4));
            }
        }
        return new ArrayList<>(names);
    }

    private void bringOver(int first, boolean replaceFirst) {
        for (int i = first; i < mSaves.size(); i++) {
            Outcome outcome = bringOne(mSaves.get(i), replaceFirst && i == first);
            int save = i;
            if (outcome == null) {
                tell(() -> {
                    mBusy = false;
                    mNextSave = save;
                    mStep = Step.REPLACE;
                });
                return;
            }
            tellAnyway(() -> {
                mNextSave = save;
                addOutcome(outcome);
            });
        }
        tell(() -> {
            mBusy = false;
            mStep = Step.DONE;
            write(mContext, null);
        });
    }

    /** Null when the phone has one of this name, and the player has to say which one stays. */
    private Outcome bringOne(PhoneSetup.FolderSave save, boolean replace) {
        byte[][] data = new byte[save.types.length][];
        int left = PhoneSetup.MAX_CHARACTER_BYTES;
        try {
            for (int i = 0; i < data.length; i++) {
                data[i] = mSource.read(mEntries.get(save.entries[i]), left, mSignal);
                if (data[i] == null) {
                    return Outcome.TOO_LARGE;
                }
                left -= data[i].length;
            }
        } catch (IOException e) {
            mSignal.throwIfCanceled();
            return Outcome.UNREADABLE;
        }
        mSignal.throwIfCanceled();
        String result = PhoneSetup.folderImport(mRun, SetupActivity.saveDir(mContext),
                SetupActivity.backupDir(mContext), save.name, save.types, data, replace);
        if (result.equals("nospace") || result.equals("failed")) {
            String problem = PhoneSetup.savesProblem(SetupActivity.saveDir(mContext), "", save.name);
            tellAnyway(() -> mProblem = mProblem.isEmpty() ? problem : mProblem);
        }
        switch (result) {
            case "saved": return Outcome.ADDED;
            case "kept": return Outcome.REPLACED;
            case "exists":
                mNote = PhoneSetup.beforeReplace(AppSupport.dataDir(mContext), AppSupport.sharedDir(mContext), "",
                        save.name, data[Arrays.asList(save.types).indexOf("d2s")]);
                return null;
            case "badsave": return Outcome.REFUSED;
            case "nospace": return Outcome.NO_SPACE;
            case "stale": throw new OperationCanceledException();
            default: return Outcome.FAILED;
        }
    }

    // ---- between the steps ----

    private void filesSettled() {
        mBusy = false;
        PhoneSetup.FolderStatus status = PhoneSetup.folderStatus();
        String state = status.state;
        if (mMod) {
            // What can be gone on with as it is: no room, or a folder that is away.
            if (!state.equals(PhoneSetup.NO_SPACE) && !state.equals(PhoneSetup.UNREADABLE)) {
                write(mContext, null);
            }
            return;
        }
        boolean ready = state.equals(PhoneSetup.READY);
        if (mAddMod && (state.equals(PhoneSetup.FOREIGN_PATCH) || (ready && status.keptPatch))) {
            start(mContext, new FolderJob(mContext, mTree, true, false));
            return;
        }
        if (ready && status.keptPatch) {
            mKeptPatch = status.note;
        }
        mOnlyCharacters = state.equals(PhoneSetup.NO_GAME);
        if ((ready || mOnlyCharacters) && !mSaves.isEmpty()) {
            offerCharacters();
        } else if (ready) {
            write(mContext, null);
            mStep = Step.DONE;
        } else if (mCopying && (state.equals(PhoneSetup.BAD_FILE) || state.equals(PhoneSetup.MISSING))) {
            write(mContext, null);
        }
    }

    private void offerCharacters() {
        mBusy = false;
        mStep = Step.CHARACTERS;
        if (!mOnlyCharacters) {
            writeRecord(true);
        }
    }

    private void addOutcome(Outcome outcome) {
        mNames.add(mSaves.get(mNextSave).name);
        mOutcomes.add(outcome);
    }

    // ---- the record and the right to read the folder ----

    static Record record(Context context) {
        if (!sRecordRead) {
            sRecordRead = true;
            SharedPreferences saved = prefs(context);
            String tree = saved.getString("tree", null);
            // A backup can bring the record to a phone that has no such folder.
            if (tree != null && hasGrant(context, Uri.parse(tree))) {
                sRecord = new Record(Uri.parse(tree), saved.getString("folder", ""),
                        saved.getBoolean("videos", false), saved.getBoolean("filesDone", false),
                        saved.getBoolean("foreignPatch", false), saved.getBoolean("keepPatch", false),
                        saved.getString("keptPatch", ""), saved.getBoolean("mod", false),
                        saved.getBoolean("single", false), saved.getBoolean("addMod", false));
            }
        }
        return sRecord;
    }

    private void writeRecord(boolean filesDone) {
        if (hasGrant(mContext, mTree)) {
            write(mContext, new Record(mTree, mFolder, mVideos, filesDone, mForeignPatch, mKeepPatch,
                    mKeptPatch, mMod, mSingle, mAddMod));
        }
    }

    private static void write(Context context, Record record) {
        sRecord = record;
        sRecordRead = true;
        SharedPreferences.Editor editor = prefs(context).edit().clear();
        if (record != null) {
            editor.putString("tree", record.tree.toString()).putString("folder", record.folder)
                    .putBoolean("videos", record.videos).putBoolean("filesDone", record.filesDone)
                    .putBoolean("foreignPatch", record.foreignPatch)
                    .putBoolean("keepPatch", record.keepPatch).putString("keptPatch", record.keptPatch)
                    .putBoolean("mod", record.mod).putBoolean("single", record.single)
                    .putBoolean("addMod", record.addMod);
        }
        editor.commit();
    }

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences("folder", Context.MODE_PRIVATE);
    }

    static void takeGrant(Context context, Uri tree) {
        try {
            context.getContentResolver().takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            // It lasts only as long as the screen then: enough to copy, not to go on after the app was closed.
        }
    }

    private static boolean hasGrant(Context context, Uri tree) {
        for (UriPermission grant : context.getContentResolver().getPersistedUriPermissions()) {
            if (grant.isReadPermission() && grant.getUri().equals(tree)) {
                return true;
            }
        }
        return false;
    }

    /** Every one but the job's and the record's. */
    static void releaseGrants(Context context) {
        ContentResolver resolver = context.getContentResolver();
        Record record = record(context);
        for (UriPermission grant : resolver.getPersistedUriPermissions()) {
            Uri tree = grant.getUri();
            boolean jobs = sCurrent != null && sCurrent.mTree.equals(tree);
            boolean records = record != null && record.tree.equals(tree);
            if (grant.isReadPermission() && !jobs && !records) {
                resolver.releasePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            }
        }
    }
}
