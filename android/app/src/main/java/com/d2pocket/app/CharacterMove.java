package com.d2pocket.app;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.content.pm.ResolveInfo;
import android.content.pm.Signature;
import android.net.Uri;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;
import android.util.Log;

import java.io.FileDescriptor;
import java.io.IOException;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Characters from a mod's separate app into that mod (CharacterMove.h). What the app handed over last stays in the
 * process, so that the pages can go on after the screen was made anew. The app's name is in no log.
 */
final class CharacterMove {
    private static final String ACTION = "com.d2pocket.action.COPY_CHARACTERS";
    private static final String CERTIFICATE = "773d0cacd43fbf043bc4da40c76b7601efd008ed7bccfb9a9df3c256857a8dce";

    /** What the other app answers besides RESULT_OK and RESULT_CANCELED. */
    static final int GAME_OPEN = 1;  // it has said so itself
    static final int NO_CHARACTERS = 2;

    /** For the list of mods. */
    static final class Info {
        boolean app;  // it is there and genuine
        Map<String, PhoneSetup.MoveSummary> mods = new HashMap<>();  // those that its characters can belong to

        void take(Info other) {
            app = other.app;
            mods = other.mods;
        }
    }

    /** One that was asked for, and how it went. */
    static final class Done {
        final String name;
        final boolean replaced;
        final String how;  // PhoneSetup.moveBring's, or KEPT

        Done(String name, boolean replaced, String how) {
            this.name = name;
            this.replaced = replaced;
            this.how = how;
        }
    }

    static final String KEPT = "kept";

    /** For a check: from an answer that waited, during which the characters may have been played on there. */
    static final String STALE = "stale";
    private static final long FRESH_SECONDS = 15;  // writing it is the last thing the app does

    /** D2Pocket was left since the other app answered, so that one may be played now. In the process, as the screen can go. */
    private static boolean sLeft;

    /** The one that is here, or null; from the UI thread, and one worker at a time that the UI thread waits for. */
    private static CharacterMove sCurrent;

    final String game;
    final List<PhoneSetup.MoveCharacter> characters;
    final boolean mayGo;
    final List<Done> done = new ArrayList<>();
    private final List<PhoneSetup.MoveCharacter> mLeft = new ArrayList<>();
    private final String mDataDir;
    private final String mSharedDir;
    private String mNewer = "";

    private CharacterMove(String dataDir, String sharedDir, String game, PhoneSetup.MoveLook look) {
        mDataDir = dataDir;
        mSharedDir = sharedDir;
        this.game = game;
        characters = look.characters;
        mayGo = look.mayGo;
        for (PhoneSetup.MoveCharacter one : characters) {
            if (one.offered) {
                mLeft.add(one);
            }
        }
    }

    static CharacterMove current() {
        return sCurrent;
    }

    static void answered() {
        sLeft = false;
    }

    static void left() {
        sLeft = true;
    }

    static boolean wasLeft() {
        return sLeft;
    }

    static void end() {
        if (sCurrent != null) {
            sCurrent = null;
            PhoneSetup.moveEnd();
        }
    }

    // ---- the app ----

    /**
     * The screen of the one genuine app that hands over characters. A stranger's does not count, so it can't stand in
     * the way; with two genuine ones nobody knows which, and it is null.
     */
    static ComponentName findApp(Context context) {
        PackageManager packages = context.getPackageManager();
        ComponentName found = null;
        for (ResolveInfo one : packages.queryIntentActivities(new Intent(ACTION), 0)) {
            if (!isGenuine(packages, context.getPackageName(), one.activityInfo.packageName)) {
                continue;
            }
            if (found != null) {
                return null;
            }
            found = new ComponentName(one.activityInfo.packageName, one.activityInfo.name);
        }
        return found;
    }

    private static boolean isGenuine(PackageManager packages, String own, String other) {
        String signer = signerOf(packages, other);
        return signer != null && (signer.equals(CERTIFICATE) || signer.equals(signerOf(packages, own)));
    }

    /** The SHA-256 of the certificate; null for more than one signer. */
    @SuppressWarnings("deprecation")
    private static String signerOf(PackageManager packages, String name) {
        try {
            Signature[] signers;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                PackageInfo info = packages.getPackageInfo(name, PackageManager.GET_SIGNING_CERTIFICATES);
                signers = info.signingInfo == null ? null : info.signingInfo.getApkContentsSigners();
            } else {
                signers = packages.getPackageInfo(name, PackageManager.GET_SIGNATURES).signatures;
            }
            if (signers == null || signers.length != 1) {
                return null;
            }
            StringBuilder text = new StringBuilder();
            for (byte part : MessageDigest.getInstance("SHA-256").digest(signers[0].toByteArray())) {
                text.append(String.format(Locale.ROOT, "%02x", part));
            }
            return text.toString();
        } catch (PackageManager.NameNotFoundException e) {
            return null;  // it was removed just now
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }

    // ---- workers ----

    static Info look(Context context, String dataDir, String sharedDir) {
        Info info = new Info();
        for (PhoneSetup.MoveSummary one : PhoneSetup.moveSummaries(dataDir, sharedDir)) {
            info.mods.put(one.id, one);
        }
        info.app = !info.mods.isEmpty() && findApp(context) != null;
        return info;
    }

    /** Takes in what is at the address that the app answered with; then it is the current one. PhoneSetup.moveRead's words, or STALE. */
    static String read(Context context, Uri zip, String dataDir, String sharedDir, String game, boolean check) {
        PhoneSetup.stopAndWait();
        PhoneSetup.folderEnd();
        ComponentName app = findApp(context);
        if (app == null || !isFrom(context, zip, app.getPackageName())) {
            Log.w("D2Pocket", "The characters are not from the separate app");
            return PhoneSetup.MOVE_BROKEN;
        }
        String result;
        try (ParcelFileDescriptor in = context.getContentResolver().openFileDescriptor(zip, "r")) {
            if (in == null) {
                return PhoneSetup.MOVE_BROKEN;
            }
            if (check && !isFresh(in.getFileDescriptor())) {
                return STALE;
            }
            result = PhoneSetup.moveRead(dataDir, sharedDir, game, app.getPackageName(), in.getFd());
        } catch (IOException | RuntimeException e) {  // a provider throws what it likes, and with the address in it
            Log.w("D2Pocket", "Failed to read the characters: " + e.getClass().getSimpleName());
            return PhoneSetup.MOVE_BROKEN;
        }
        if (result.equals(PhoneSetup.MOVE_OK)) {
            sCurrent = new CharacterMove(dataDir, sharedDir, game, PhoneSetup.moveLook());
        }
        return result;
    }

    private static boolean isFresh(FileDescriptor file) {
        try {
            StructStat stat = Os.fstat(file);
            long age = System.currentTimeMillis() / 1000 - stat.st_mtime;
            return OsConstants.S_ISREG(stat.st_mode) && age >= 0 && age <= FRESH_SECONDS;
        } catch (ErrnoException e) {
            return false;
        }
    }

    private static boolean isFrom(Context context, Uri zip, String app) {
        if (!"content".equals(zip.getScheme()) || zip.getAuthority() == null) {
            return false;
        }
        ProviderInfo provider = context.getPackageManager().resolveContentProvider(zip.getAuthority(), 0);
        return provider != null && app.equals(provider.packageName);
    }

    /** Brings the next ones over until there is one to ask about, or none left. */
    void bringNext() {
        while (!mLeft.isEmpty()) {
            String name = mLeft.get(0).name;
            String how = PhoneSetup.moveBring(name, false);
            if (how.equals(PhoneSetup.MOVE_EXISTS)) {
                mNewer = PhoneSetup.newerElsewhere(mDataDir, mSharedDir, game, name);
                return;
            }
            settle(new Done(name, false, how));
        }
    }

    void answer(boolean replace) {
        String name = mLeft.get(0).name;
        if (replace) {
            settle(new Done(name, true, PhoneSetup.moveBring(name, true)));
        } else {
            PhoneSetup.moveKeep(name);  // where that can't be noted, it is offered again
            settle(new Done(name, false, KEPT));
        }
        bringNext();
    }

    private void settle(Done one) {
        done.add(one);
        mLeft.remove(0);
    }

    // ---- after them ----

    /** The one to ask about, or null when all are done. */
    PhoneSetup.MoveCharacter asked() {
        return mLeft.isEmpty() ? null : mLeft.get(0);
    }

    /** What is known of a newer one of that name on another phone; empty for nothing. */
    String newerElsewhere() {
        return mNewer;
    }

    boolean hasOffered() {
        return !mLeft.isEmpty();
    }
}
