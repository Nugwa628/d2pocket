package com.d2pocket.app;

import android.content.ContentResolver;
import android.content.Context;
import android.database.ContentObserver;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.zip.CRC32;

/** A folder or a file the player chose in Android's picker: lists and opens it, and knows nothing of the game. */
final class FolderSource {
    static final class Entry {
        final String id;
        final String dir;  // "" for the chosen folder, "/Save" for one in it
        final int depth;
        final String name;
        final long size;
        final long modified;

        Entry(String id, String dir, int depth, String name, long size, long modified) {
            this.id = id;
            this.dir = dir;
            this.depth = depth;
            this.name = name;
            this.size = size;
            this.modified = modified;
        }
    }

    static final class Listing {
        final List<Entry> files = new ArrayList<>();
        final List<String> deeper = new ArrayList<>();  // the folders below the last level that is looked at
        boolean unread;  // some folder in it could not be read
        boolean cut;     // it holds more than is looked at
    }

    private static final int MAX_DEPTH = 3;
    private static final int MAX_ENTRIES = 20000;
    private static final long ASK_AGAIN_MS = 5000;
    private static final long GIVE_UP_MS = 60000;
    private static final String PHONE_STORAGE = "com.android.externalstorage.documents";
    private static final String ANDROID_FOLDER = "primary:Android";
    private static final String[] COLUMNS = {
        Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE,
        Document.COLUMN_LAST_MODIFIED,
    };

    private final ContentResolver mResolver;
    private final Uri mTree;
    private final boolean mSingle;  // mTree is a file's own address, not a folder's
    private final String mRoot;
    private long mLastAnswer;  // when a folder last said all it holds: many that never do cost one wait

    FolderSource(Context context, Uri picked, boolean single) {
        mResolver = context.getContentResolver();
        mTree = picked;
        mSingle = single;
        mRoot = single ? String.valueOf(picked.getLastPathSegment()) : DocumentsContract.getTreeDocumentId(picked);
    }

    private Uri uri(String id) {
        return mSingle ? mTree : DocumentsContract.buildDocumentUriUsingTree(mTree, id);
    }

    /** Whether it is the app's own folder, or one in it. */
    static boolean isOwn(Uri tree, String packageName) {
        String id = DocumentsContract.getTreeDocumentId(tree);
        return PHONE_STORAGE.equals(tree.getAuthority()) && isIn(id, ANDROID_FOLDER + "/data/" + packageName);
    }

    /** On the phone, a card or a stick. Another app's folder could be this app's own in disguise. */
    boolean isOnStorage() {
        return PHONE_STORAGE.equals(mTree.getAuthority());
    }

    private static boolean isIn(String id, String folder) {
        return id.regionMatches(true, 0, folder, 0, folder.length())
                && (id.length() == folder.length() || id.charAt(folder.length()) == '/');
    }

    /** Its name as far as its address tells it, without asking anyone. */
    String shortName() {
        return mRoot.substring(Math.max(mRoot.lastIndexOf('/'), mRoot.lastIndexOf(':')) + 1);
    }

    String name(CancellationSignal signal) throws IOException {
        try (Cursor cursor = mResolver.query(uri(mRoot),
                new String[] { Document.COLUMN_DISPLAY_NAME }, null, null, null, signal)) {
            String name = cursor != null && cursor.moveToFirst() ? cursor.getString(0) : null;
            return name != null ? name : shortName();
        } catch (RuntimeException e) {
            signal.throwIfCanceled();
            throw new IOException(e);
        }
    }

    /** Level by level, so that the limit cuts off the deepest ones. Throws when the chosen one can't be read. */
    Listing list(CancellationSignal signal) throws IOException {
        Listing listing = new Listing();
        if (mSingle) {
            listing.files.add(readFile(mRoot, signal));
            return listing;
        }
        ArrayDeque<Entry> folders = new ArrayDeque<>();
        folders.add(new Entry(mRoot, "", 0, "", 0, 0));
        int left = MAX_ENTRIES;
        while (!folders.isEmpty()) {
            Entry folder = folders.remove();
            if (isOnStorage() && isIn(folder.id, ANDROID_FOLDER)) {
                listing.cut = true;
                continue;
            }
            List<Entry> subfolders = new ArrayList<>();
            List<Entry> files = new ArrayList<>();
            try {
                readFolder(folder, subfolders, files, signal);
            } catch (IOException e) {
                if (folder.depth == 0) {
                    throw e;
                }
                listing.unread = true;
                continue;
            }
            left -= subfolders.size() + files.size();
            if (left < 0) {
                files = files.subList(0, Math.max(0, files.size() + left));
            }
            listing.files.addAll(files);
            if (left <= 0) {
                listing.cut = true;
                break;
            }
            if (folder.depth < MAX_DEPTH) {
                folders.addAll(subfolders);
            } else if (!subfolders.isEmpty()) {
                listing.cut = true;
                for (Entry subfolder : subfolders) {
                    listing.deeper.add(subfolder.dir);
                }
            }
        }
        return listing;
    }

    private Entry readFile(String id, CancellationSignal signal) throws IOException {
        try (Cursor cursor = mResolver.query(uri(id), COLUMNS, null, null, null, signal)) {
            if (cursor == null || !cursor.moveToFirst() || cursor.getString(1) == null) {
                throw new IOException("no answer");
            }
            return new Entry(id, "", 0, cursor.getString(1), cursor.getLong(3), cursor.getLong(4));
        } catch (RuntimeException e) {
            signal.throwIfCanceled();
            throw new IOException(e);
        }
    }

    /** Whether the file is known to be another one than when the folder was listed. */
    boolean hasChanged(Entry entry, CancellationSignal signal) {
        try {
            Entry now = readFile(entry.id, signal);
            return (entry.size > 0 && now.size > 0 && now.size != entry.size)
                    || (entry.modified > 0 && now.modified > 0 && now.modified != entry.modified);
        } catch (IOException e) {
            return false;  // gone by now, but what came in was read before that
        }
    }

    private void readFolder(Entry folder, List<Entry> subfolders, List<Entry> files, CancellationSignal signal)
            throws IOException {
        Uri uri = DocumentsContract.buildChildDocumentsUriUsingTree(mTree, folder.id);
        boolean waited = false;  // after one that never answered, the next still gets a wait of its own
        while (true) {
            try (Cursor cursor = mResolver.query(uri, COLUMNS, null, null, null, signal)) {
                if (cursor == null) {
                    throw new IOException("no answer");
                }
                Bundle extras = cursor.getExtras();
                if (extras.getString(DocumentsContract.EXTRA_ERROR) != null) {
                    throw new IOException(extras.getString(DocumentsContract.EXTRA_ERROR));
                }
                if (extras.getBoolean(DocumentsContract.EXTRA_LOADING)) {
                    // For the chosen folder itself the player decides how long to wait.
                    if (folder.depth > 0 && waited && SystemClock.elapsedRealtime() - mLastAnswer > GIVE_UP_MS) {
                        throw new IOException("still loading");
                    }
                    waitForNews(cursor, signal);
                    waited = true;
                    continue;
                }
                while (cursor.moveToNext()) {
                    String id = cursor.getString(0);
                    String name = cursor.getString(1);
                    if (id == null || name == null) {
                        continue;
                    }
                    if (Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                        subfolders.add(new Entry(id, folder.dir + "/" + name, folder.depth + 1, name, 0, 0));
                    } else {
                        files.add(new Entry(id, folder.dir, folder.depth, name, cursor.getLong(3), cursor.getLong(4)));
                    }
                }
                mLastAnswer = SystemClock.elapsedRealtime();
                return;
            } catch (RuntimeException e) {
                signal.throwIfCanceled();
                throw new IOException(e);
            }
        }
    }

    /** A folder in the cloud answers with what it has and says later that there is more. */
    private static void waitForNews(Cursor cursor, CancellationSignal signal) throws IOException {
        CountDownLatch news = new CountDownLatch(1);
        ContentObserver observer = new ContentObserver(null) {
            @Override
            public void onChange(boolean selfChange) {
                news.countDown();
            }
        };
        cursor.registerContentObserver(observer);
        signal.setOnCancelListener(news::countDown);
        try {
            // The news may have come before the observer: then the next question gets the answer.
            news.await(ASK_AGAIN_MS, TimeUnit.MILLISECONDS);
        } catch (InterruptedException e) {
            throw new IOException(e);
        } finally {
            signal.setOnCancelListener(null);
            cursor.unregisterContentObserver(observer);
        }
        signal.throwIfCanceled();
    }

    ParcelFileDescriptor open(Entry entry, CancellationSignal signal) throws IOException {
        try {
            ParcelFileDescriptor file = mResolver.openFileDescriptor(uri(entry.id), "r", signal);
            if (file == null) {
                throw new IOException("no answer");
            }
            return file;
        } catch (RuntimeException e) {
            signal.throwIfCanceled();
            throw new IOException(e);
        }
    }

    /** For a file the folder names no size for; 0 when nobody knows it. */
    long findSize(Entry entry, CancellationSignal signal) {
        try (ParcelFileDescriptor file = open(entry, signal)) {
            return Math.max(0, file.getStatSize());
        } catch (IOException e) {
            return 0;
        }
    }

    /** The whole file, or null when it is longer than the limit. */
    byte[] read(Entry entry, int limit, CancellationSignal signal) throws IOException {
        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(open(entry, signal))) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] part = new byte[16384];
            for (int got; (got = in.read(part)) >= 0; ) {
                if (out.size() + got > limit) {
                    return null;
                }
                out.write(part, 0, got);
            }
            return out.toByteArray();
        }
    }

    /** The CRC-32 of the last tail bytes of a file that is size long. */
    long tailCrc(Entry entry, long size, int tail, CancellationSignal signal) throws IOException {
        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(open(entry, signal))) {
            byte[] part = new byte[65536];
            // Goes there at once in a real file, and reads up to there in what a provider pipes in.
            for (long left = size - tail; left > 0; ) {
                signal.throwIfCanceled();
                long gone = skip(in, left);
                if (gone <= 0) {
                    gone = in.read(part, 0, (int) Math.min(left, part.length));
                }
                if (gone <= 0) {
                    throw new IOException("shorter than it said");
                }
                left -= gone;
            }
            CRC32 crc = new CRC32();
            for (int left = tail; left > 0; ) {
                int got = in.read(part, 0, Math.min(left, part.length));
                if (got <= 0) {
                    throw new IOException("shorter than it said");
                }
                crc.update(part, 0, got);
                left -= got;
            }
            return crc.getValue();
        }
    }

    private static long skip(InputStream in, long count) {
        try {
            return in.skip(count);
        } catch (IOException e) {
            return 0;  // a pipe can't
        }
    }
}
