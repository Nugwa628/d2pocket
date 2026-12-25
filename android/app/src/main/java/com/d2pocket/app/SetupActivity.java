package com.d2pocket.app;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.StyleSpan;
import android.util.TypedValue;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Space;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.function.BiConsumer;
import java.util.function.Consumer;
import java.util.function.Supplier;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The screen outside the game: it gets the files from the player's PC, or from a folder on the phone (FolderPages), and
 * has the mods and the choice of the game (ModPages).
 */
public class SetupActivity extends Activity {
    /** The page to open with. The launcher's shortcut has none: it is for the files. */
    static final String EXTRA_PAGE = "com.d2pocket.app.PAGE";
    static final String PAGE_ANY = "any";  // what it shows already, or what is needed first
    static final String PAGE_FILES = "files";
    static final String PAGE_CHOOSE = "choose";
    static final String PAGE_MODS = "mods";

    private static final int BACKGROUND = 0xFF0D0A08;
    static final int CARD = 0xFF1A130D;
    private static final int TITLE = 0xFFFFE8AB;
    static final int TEXT = 0xFFEDDEBA;
    static final int DIM = 0xFFB9A57E;
    private static final int CODE = 0xFFFFF3D0;
    private static final int BAR = 0xFFC9AB70;
    private static final int BAR_EMPTY = 0xFF2B2118;
    static final int WRONG = 0xFFFF9B7A;

    private static final long POLL_MS = 250;
    private static final int PICK_FOLDER = 1;
    private static final int PICK_MOD_FOLDER = 2;
    private static final int PICK_MOD_FILE = 3;
    private static final int PICK_BACKUP = 4;
    private static final int ASK_APP = 5;
    private static final int NO_ANSWER = -2;
    private static final int NOTE_LETTERS = 12;    // room for a note beside the buttons; with less it goes to the words
    private static final int SCROLL_HEIGHT = 130;  // and the words at least this under a title that stays
    private static final Pattern FILE_NAME = Pattern.compile("\\w+\\.mpq", Pattern.CASE_INSENSITIVE);

    /** STATUS shows the server's state and STOP_COPYING lies over it; in FOLDER the server is stopped. */
    private enum Page { STATUS, STOP_COPYING, FOLDER, MODS }

    /** What the controller's focus can be on. draw gets whether it is, and whether to show the ring. */
    private static final class Item {
        final View view;
        final BiConsumer<Boolean, Boolean> draw;

        Item(View view, BiConsumer<Boolean, Boolean> draw) {
            this.view = view;
            this.draw = draw;
        }
    }

    // The newest one: an older one that is still being destroyed must not stop its server.
    private static SetupActivity sCurrent;

    // One at a time and in the process: the screen can go while it works, and the lock stays until it is done.
    private static boolean sWorking;
    private static Consumer<SetupActivity> sThen;  // to close when the work is done, and then this
    private static boolean sClosing;               // that is the work
    private static boolean sTidied;  // since the lock was taken

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mPoll = new Runnable() {
        @Override
        public void run() {
            mHandler.postDelayed(this, POLL_MS);  // first: what is shown may end the polling
            showStatus();
        }
    };

    private final FolderPages mFolder = new FolderPages(this);
    private final ModPages mMods = new ModPages(this);
    private String mOpen;     // a page of the intent, until the lock is there
    private boolean mMod;     // the server's task: a mod
    private boolean mAsking;  // the server has yet to take that task from here; else it can change on the PC
    private Page mPage = Page.STATUS;
    private PhoneSetup.Status mStatus;
    private boolean mVisible;
    private boolean mInUse;  // and not another app beside it
    private Uri mPicked;  // waits for the game to be closed
    private int mPickedFor;
    private Integer mAnswer;  // of the separate app, like mPicked

    private LinearLayout mRoot;
    private ScrollView mScroll;
    private LinearLayout mBody;
    private LinearLayout mBottom;
    private TextView mTitle;
    private TextView mNote;
    private int mFitWidth;
    private int mFitHeight;
    private String mShown = "";
    private TextView mCurrent;
    private TextView mCount;
    private TextView mAmount;
    private Bar mBar;

    private final List<SetupButton> mButtons = new ArrayList<>();  // at the bottom
    private final List<Item> mItems = new ArrayList<>();  // those in the page, then the buttons
    private int mFocus;
    private boolean mShowFocus;
    private int mKeyDown;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        sCurrent = this;
        AppSupport.exportStoragePaths(this);
        PhoneSetup.loadLibraries();
        Page page = savedInstanceState == null ? null : stored(Page.class, savedInstanceState, "page");
        if (page != null && mMods.restore(savedInstanceState)) {
            mPage = page;
            mMod = savedInstanceState.getBoolean("mod");
        } else {
            mOpen = getIntent().getStringExtra(EXTRA_PAGE);
        }

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams params = getWindow().getAttributes();
            params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(params);
        }
        mRoot = new LinearLayout(this);
        mRoot.setOrientation(LinearLayout.VERTICAL);
        mRoot.setBackgroundColor(BACKGROUND);
        mRoot.setOnApplyWindowInsetsListener((view, insets) -> {
            setMargins(insets);
            mMods.liftField(view, insets);
            return insets;
        });
        setMargins(null);
        mRoot.addOnLayoutChangeListener((view, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
            if (!mShown.isEmpty() && (roomWidth() != mFitWidth || roomHeight() != mFitHeight)) {
                mHandler.post(this::showAgain);
            }
        });
        setContentView(mRoot);
        AppSupport.applyImmersiveFullscreen(getWindow());
    }

    /** Null for what this version does not know: Android keeps the state over an update, and 0.1.1 wrote a number. */
    static <T extends Enum<T>> T stored(Class<T> type, Bundle state, String key) {
        String name = state.getString(key);
        for (T one : type.getEnumConstants()) {
            if (one.name().equals(name)) {
                return one;
            }
        }
        return null;
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putString("page", (mPage == Page.STOP_COPYING ? Page.STATUS : mPage).name());
        outState.putBoolean("mod", mMod);
        mMods.save(outState);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        String page = intent.getStringExtra(EXTRA_PAGE);
        if (page != null) {
            mOpen = page;
        } else if (mPage == Page.MODS && mMods.isChoice()) {
            mOpen = PAGE_FILES;
        }
        enter();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request >= PICK_FOLDER && request <= PICK_BACKUP && result == RESULT_OK && data != null
                && data.getData() != null) {
            mPicked = data.getData();
            mPickedFor = request;
            if (request != PICK_BACKUP) {
                FolderJob.takeGrant(this, mPicked);
            }
            enter();
        } else if (request == ASK_APP) {
            CharacterMove.answered();
            mPicked = result == RESULT_OK && data != null ? data.getData() : null;
            mPickedFor = request;
            mAnswer = mPicked != null || result != RESULT_OK ? result : NO_ANSWER;
            enter();
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        mVisible = true;
        mShowFocus = hasController();
        enter();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            mInUse = true;
        }
    }

    @Override
    protected void onPause() {
        super.onPause();
        leftAlone();
    }

    /** From Android 10 two apps beside each other are both resumed, and only the one in use is on top. */
    @Override
    public void onTopResumedActivityChanged(boolean top) {
        super.onTopResumedActivityChanged(top);
        if (top) {
            mInUse = true;
        } else {
            leftAlone();
        }
    }

    private void leftAlone() {
        mInUse = false;
        if (!isChangingConfigurations()) {
            mMods.leftAlone();
        }
    }

    @Override
    protected void onStop() {
        super.onStop();
        mVisible = false;
        mHandler.removeCallbacks(mPoll);
        if (mStatus != null && !isFinishing() && !isChangingConfigurations()) {
            PhoneSetup.setForeground(false);
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (isFinishing() && sCurrent == this) {
            close(screen -> {
            });
            mHandler.removeCallbacks(mPoll);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            AppSupport.applyImmersiveFullscreen(getWindow());
        }
    }

    void enter() {
        if (!mVisible || isFinishing()) {
            return;
        }
        mHandler.removeCallbacks(mPoll);
        if (!OpenLock.tryHold(this)) {
            mStatus = null;
            showGameIsOpen();
            return;
        }
        // It was opened again while it closed.
        sThen = sClosing ? SetupActivity::enter : null;
        if (sWorking) {
            waitInPlace();
            return;
        }
        if (!sTidied) {
            String dataDir = AppSupport.dataDir(this);
            String sharedDir = AppSupport.sharedDir(this);
            work(() -> {
                PhoneSetup.modTidy(dataDir, sharedDir);
                return PhoneSetup.keptSaves(dataDir, sharedDir);
            }, (screen, kept) -> {
                sTidied = kept.isEmpty() || screen.mVisible;
                if (kept.isEmpty() || !screen.mVisible || screen.mPicked != null || screen.mAnswer != null) {
                    screen.enter();
                    return;
                }
                Page page = screen.mPage;
                String open = screen.mOpen;
                screen.mOpen = null;
                screen.mMods.tellKept(kept, () -> {
                    screen.mPage = page;
                    screen.mOpen = open;
                    screen.enter();
                });
            });
            return;
        }
        if (mAnswer != null) {
            int answer = mAnswer;
            Uri zip = mPicked;
            mAnswer = null;
            mPicked = null;
            if (zip != null) {
                mMods.moveFrom(zip);
            } else {
                mMods.moveAnswer(answer);
            }
            return;
        }
        if (mPicked != null) {
            Uri picked = mPicked;
            mPicked = null;
            if (mPickedFor == PICK_BACKUP) {
                mMods.backUpTo(picked);
                return;
            }
            if (mPickedFor == PICK_FOLDER) {
                FolderJob.choose(this, picked);
            } else {
                FolderJob.chooseMod(this, picked, mPickedFor == PICK_MOD_FILE);
            }
        }
        if (mOpen != null && !mOpen.equals(PAGE_ANY) && FolderJob.current() == null) {
            mPage = Page.STATUS;  // not the folder's page from before
        }
        if (mPage == Page.FOLDER || FolderJob.current() != null) {
            openFolder();
            return;
        }
        FolderJob.releaseGrants(this);
        if (mOpen != null) {
            String open = mOpen;
            mOpen = null;
            if (open.equals(PAGE_CHOOSE) || open.equals(PAGE_MODS)) {
                mMods.openFromGame(open.equals(PAGE_MODS));
                return;
            }
            if (open.equals(PAGE_FILES)) {
                openServer(false);
                return;
            }
        }
        if (mPage == Page.MODS) {
            if (mMods.isWithoutServer()) {
                PhoneSetup.stopSoon();
                mStatus = null;
            }
            PhoneSetup.setForeground(true);
            mMods.refresh();
            mPoll.run();
            return;
        }
        if (PhoneSetup.isStopping()) {
            enterOnceStopped();
            return;
        }
        PhoneSetup.setForeground(true);
        String state = PhoneSetup.status().state;
        if (state.equals(PhoneSetup.STOPPED) || state.equals(PhoneSetup.LOCKED)) {
            startServer();
        }
        mPoll.run();
    }

    /** A server can still be saving a file; until it has ended there is no new one. */
    private void enterOnceStopped() {
        waitInPlace();
        mStatus = null;
        new Thread(() -> {
            PhoneSetup.stopAndWait();
            mHandler.post(() -> {
                if (mVisible && !isFinishing() && !sClosing) {
                    enter();
                }
            });
        }, "stop").start();
    }

    /** The page stays without its buttons; only when it takes longer, "One moment" comes. */
    private void waitInPlace() {
        for (Item item : mItems) {
            item.view.setClickable(false);
        }
        mItems.clear();
        mButtons.clear();
        mShown = "";
        mHandler.removeCallbacks(mPoll);
        mHandler.postDelayed(mPoll, POLL_MS);
    }

    /** Runs what can take long for the mods. done gets the screen of that time, which can be another one, or hidden. */
    <T> void work(Supplier<T> job, BiConsumer<SetupActivity, T> done) {
        sWorking = true;
        waitInPlace();
        Handler handler = mHandler;
        new Thread(() -> {
            T result = job.get();
            handler.post(() -> {
                sWorking = false;
                if (sThen != null && !sClosing) {
                    sCurrent.endAll();
                } else {
                    done.accept(sCurrent, result);
                    sCurrent.enterIfAsked();
                }
            });
        }, "mods").start();
    }

    /** For what came in during the work: enter left it for later. */
    private void enterIfAsked() {
        if (mAnswer != null || mPicked != null || mOpen != null) {
            enter();
        }
    }

    private void startServer() {
        mAsking = false;
        PhoneSetup.startServer(AppSupport.dataDir(this), AppSupport.sharedDir(this), mMod);
    }

    /** The PC's page, for the originals and characters or for a mod. */
    void openServer(boolean mod) {
        FolderJob.end(this);
        mPage = Page.STATUS;
        mMod = mod;
        mAsking = true;
        enter();
    }

    static String saveDir(Context context) {
        return new File(AppSupport.sharedDir(context), "Save").getAbsolutePath();
    }

    static String backupDir(Context context) {
        return new File(AppSupport.sharedDir(context), "Save backup").getAbsolutePath();
    }

    /** Stops what writes files, and lets the game in once the last write is over; then comes after that. */
    private void close(Consumer<SetupActivity> then) {
        mStatus = null;
        FolderJob.end(this);
        PhoneSetup.stopSoon();
        sThen = then;
        if (!sWorking) {
            endAll();
        }
    }

    private void endAll() {
        sClosing = true;
        work(() -> {
            PhoneSetup.stopAndWait();
            PhoneSetup.folderEnd();
            return true;
        }, (screen, ended) -> {
            CharacterMove.end();
            Consumer<SetupActivity> then = sThen;
            sThen = null;
            sClosing = false;
            sTidied = false;
            OpenLock.release();
            screen.mHandler.removeCallbacks(screen.mPoll);
            then.accept(screen);
        });
    }

    void leave() {
        close(Activity::finish);
    }

    /** "Play": with a mod installed it asks which game. */
    void play() {
        if (!mMods.askForGame()) {
            start(PhoneSetup.DIABLO_2);
        }
    }

    void start(String choice) {
        if (!AppSupport.writeStartNext(this, choice)) {
            AppSupport.takeStartNext(this);  // an older one must not choose
            boolean needed = !choice.equals(PhoneSetup.DIABLO_2) || mMods.hasMod()
                    || AppSupport.readStartNext(this) != null;
            if (needed) {
                mMods.sayNotStarted();
                return;
            }
        }
        close(SetupActivity::startGame);
    }

    private void startGame() {
        if (!mVisible) {
            AppSupport.takeStartNext(this);  // Android lets no app start a screen from behind
            return;
        }
        Intent game = new Intent(this, D2PocketActivity.class).putExtras(getIntent());
        game.removeExtra(EXTRA_PAGE);
        startActivity(game);
        finish();
    }

    ModPages mods() {
        return mMods;
    }

    boolean isWorking() {
        return sWorking;
    }

    boolean isInUse() {
        return mInUse;
    }

    boolean isVisible() {
        return mVisible;
    }

    /** Not only at the next look. */
    void showNow() {
        if (mVisible) {
            showStatus();
        }
    }

    private void goTo(Page page) {
        mPage = page;
        showStatus();
    }

    private void openFolder() {
        PhoneSetup.stopSoon();
        mStatus = null;
        mPage = Page.FOLDER;
        mHandler.removeCallbacks(mPoll);
        mPoll.run();
    }

    /** From the folder's pages back to the PC's. */
    void openPc() {
        openServer(false);
    }

    /** False when the phone has no app for it. */
    boolean pickFolder() {
        return pickTree(PICK_FOLDER);
    }

    /** A mod's folder; the choice goes to FolderJob.chooseMod. */
    boolean pickModFolder() {
        return pickTree(PICK_MOD_FOLDER);
    }

    /** A mod's patch_d2.mpq alone: Android's folder screen can't open the Download folder, where it usually lies. */
    boolean pickModFile() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");  // no phone knows a type for .mpq
        return pick(intent, PICK_MOD_FILE);
    }

    /** Shows one of the pages for mods; for FolderPages too, when a folder job for a mod is at MOD_FOUND or was refused. */
    void openMods(ModPages.Page page) {
        mMods.open(page);
    }

    /** ModPages has its page set. */
    void showMods() {
        mPage = Page.MODS;
        enter();
    }

    /** Where to save a zip of this name; ModPages.backUpTo comes after it. */
    boolean pickBackup(String name) {
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/zip");
        intent.putExtra(Intent.EXTRA_TITLE, name);
        return pick(intent, PICK_BACKUP);
    }

    /** Asks the separate app for its characters; ModPages.moveFrom or moveAnswer comes after it. False: it is not there. */
    boolean askApp() {
        ComponentName app = CharacterMove.findApp(this);
        return app != null && pick(new Intent().setComponent(app), ASK_APP);
    }

    private boolean pickTree(int request) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.putExtra("android.content.extra.SHOW_ADVANCED", true);  // before Android 10 it hides the phone's storage
        return pick(intent, request);
    }

    private boolean pick(Intent intent, int request) {
        try {
            startActivityForResult(intent, request);
            return true;
        } catch (ActivityNotFoundException e) {
            return false;
        }
    }

    private void goBack() {
        if (sWorking) {
            return;
        }
        if (mPage == Page.FOLDER) {
            mFolder.goBack();
        } else if (mPage == Page.MODS) {
            mMods.goBack();
        } else if (mPage != Page.STATUS) {
            goTo(Page.STATUS);
        } else if (mStatus != null && isCopying(mStatus)) {
            goTo(Page.STOP_COPYING);
        } else if (mStatus != null && isRefused(mStatus)) {
            PhoneSetup.sendAgain();
        } else if (mStatus != null && mMod) {
            mMods.leaveAdd();
        } else {
            leave();
        }
    }

    // ---- the screens ----

    /** Draws the page anew though its words are the same. */
    private void showAgain() {
        mShown = "";
        if (mPage == Page.FOLDER || mPage == Page.MODS || mStatus != null || PhoneSetup.isStopping() || sWorking) {
            showStatus();
        } else {
            showGameIsOpen();
        }
    }

    private static boolean isCopying(PhoneSetup.Status status) {
        return status.state.equals(PhoneSetup.COPYING) || status.state.equals(PhoneSetup.MOD_COPYING);
    }

    private static boolean isRefused(PhoneSetup.Status status) {
        return status.state.equals(PhoneSetup.MOD_WINDOWS) || status.state.equals(PhoneSetup.MOD_NOT_YET)
                || status.state.equals(PhoneSetup.MOD_NONE);
    }

    private void showStatus() {
        boolean server = mPage == Page.STATUS || mPage == Page.STOP_COPYING;
        if (sWorking || (server && PhoneSetup.isStopping())) {
            if (begin(getString(R.string.setup_one_moment))) {
                end();
            }
            return;
        }
        if (mPage == Page.FOLDER) {
            mFolder.show();
            return;
        }
        if (mPage == Page.MODS) {
            mMods.show();
            return;
        }
        mStatus = PhoneSetup.status();
        if (!mStatus.state.equals(PhoneSetup.STOPPED)) {
            if (mAsking && mStatus.mod != mMod) {
                PhoneSetup.setTask(mMod);  // at the next look it has
                return;
            }
            mAsking = false;
            mMod = mStatus.mod;
        }
        if (!mMod) {
            mMods.forgetWay();
        }
        if (mStatus.state.equals(PhoneSetup.MOD_FOUND)) {
            mMods.open(ModPages.Page.FOUND);
            return;
        }
        boolean copying = isCopying(mStatus);
        if (!copying) {
            mPage = Page.STATUS;  // the question went away
        }
        if (mPage == Page.STOP_COPYING) {
            showStopCopying(R.string.setup_stop_text, () -> {
                PhoneSetup.cancel();
                goTo(Page.STATUS);
            }, () -> goTo(Page.STATUS));
        } else if (copying) {
            showCopying(mStatus, PhoneSetup::cancel);
        } else if (mStatus.state.equals(PhoneSetup.WAITING) || mStatus.state.equals(PhoneSetup.MOD_WAITING)) {
            showWaiting();
        } else {
            showMessage();
        }
    }

    private void showWaiting() {
        if (!begin(mStatus.title, String.join("\n", mStatus.steps), mStatus.note, mStatus.address, mStatus.pin,
                String.valueOf(mStatus.haveAll), getString(fromPhoneWords()))) {
            return;
        }
        LinearLayout columns = columns(false);  // the address must not go out of sight
        addColumn(columns, steps(mStatus.steps), 1);

        LinearLayout card = card();
        card.addView(text(getString(R.string.setup_address), 14, DIM));
        card.addView(new CodeText(this, mStatus.address, 24, 0), matchWrap(2));
        if (!mStatus.pin.isEmpty()) {
            card.addView(text(getString(R.string.setup_pin), 14, DIM), matchWrap(10));
            TextView pin = new CodeText(this, groupPin(mStatus.pin), 34, 0.14f);
            pin.setContentDescription(String.join(" ", mStatus.pin.split("")));
            card.addView(pin, matchWrap(2));
        }
        addColumn(columns, card, 1.15f);

        addNote(mStatus.note);
        if (mMod) {
            addModButtons();
        } else {
            addFromPhone();
            if (mStatus.haveAll) {
                addPlay();
            }
        }
        end();
    }

    void showCopying(PhoneSetup.Status status, Runnable cancel) {
        if (begin(status.title, status.note)) {
            LinearLayout row = new LinearLayout(this);
            mCurrent = text("", 17, TEXT);
            row.addView(mCurrent, weighted(1));
            mCount = text("", 17, TEXT);
            row.addView(mCount);
            mBody.addView(row, matchWrap(0));
            mBar = new Bar(this);
            mBody.addView(mBar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(12)));
            ((LinearLayout.LayoutParams) mBar.getLayoutParams()).topMargin = dp(10);
            mAmount = text("", 15, DIM);
            mBody.addView(mAmount, matchWrap(10));
            addNote(status.note);
            addButton(R.string.setup_cancel, false, cancel);
            end();
        }
        setTextIfNew(mCurrent, status.current);
        setTextIfNew(mCount, getString(R.string.setup_count, status.done, status.count));
        setTextIfNew(mAmount, status.progress);
        mBar.setPart(status.totalBytes > 0 ? (float) status.bytes / status.totalBytes : 0);
    }

    /** Every state that has only words and buttons. */
    private void showMessage() {
        String state = mStatus.state;
        if (!begin(mStatus.title, state, mStatus.text, mStatus.note, String.valueOf(mStatus.haveAll),
                getString(fromPhoneWords()))) {
            return;
        }
        addText(mStatus.text);
        addDim(mStatus.note);
        if (isRefused(mStatus)) {
            addButton(R.string.setup_ok, true, PhoneSetup::sendAgain);
            end();
            return;
        }
        if (mMod) {
            addModButtons();
        } else if (!state.equals(PhoneSetup.READY)) {
            addFromPhone();
        }
        if (!mMod && (state.equals(PhoneSetup.READY) || (state.equals(PhoneSetup.NO_NETWORK) && mStatus.haveAll))) {
            addPlay();
        } else if (state.equals(PhoneSetup.LOCKED) || state.equals(PhoneSetup.STOPPED)) {
            addButton(R.string.setup_start_again, true, this::startServer);
        } else if (!state.equals(PhoneSetup.NO_NETWORK)) {
            addButton(R.string.setup_send_again, true, PhoneSetup::sendAgain);
        }
        end();
    }

    void showStopCopying(int text, Runnable stop, Runnable keep) {
        if (!begin(getString(R.string.setup_stop_title))) {
            return;
        }
        addText(getString(text));
        addButton(R.string.setup_stop, false, stop);
        addButton(R.string.setup_keep_copying, true, keep);
        end();
    }

    private void showGameIsOpen() {
        mPage = Page.STATUS;
        if (!begin(getString(R.string.setup_game_open_title))) {
            return;
        }
        addText(getString(R.string.setup_game_open_text));
        addButton(R.string.setup_try_again, true, this::enter);
        end();
    }

    // ---- the parts ----

    /** Clears the screen for these words; false when they are what it shows already. */
    boolean begin(String title, String... rest) {
        String shown = mPage + "\n" + title + "\n" + String.join("\n", rest);
        if (shown.equals(mShown)) {
            return false;
        }
        mShown = shown;
        mKeyDown = 0;
        mButtons.clear();
        mItems.clear();
        mNote = null;
        mRoot.removeAllViews();

        mTitle = text(title, 23, TITLE);
        mTitle.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        mRoot.addView(mTitle);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            mTitle.setAccessibilityHeading(true);
            mRoot.setAccessibilityPaneTitle(title);  // a screen reader reads it out when it changes
        }

        mBody = new LinearLayout(this);
        mBody.setOrientation(LinearLayout.VERTICAL);
        mBody.setGravity(Gravity.CENTER_VERTICAL);
        mScroll = new ScrollView(this);
        mScroll.setFillViewport(true);
        mScroll.setFocusable(false);
        mScroll.addView(mBody);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1);
        params.topMargin = params.bottomMargin = dp(8);
        mRoot.addView(mScroll, params);

        mBottom = new LinearLayout(this);
        mBottom.setOrientation(LinearLayout.VERTICAL);
        mBottom.setMinimumHeight(dp(56));
        // The ring's room lies outside the margins, so that the buttons line up with the text.
        LinearLayout.LayoutParams bottom = matchWrap(0);
        bottom.leftMargin = bottom.rightMargin = -SetupButton.margin(this);
        mRoot.addView(mBottom, bottom);
        mRoot.setClipToPadding(false);
        return true;
    }

    void end() {
        end(null);
    }

    /** focus: what the controller starts on; null for the main button, which is always the last. */
    void end(View focus) {
        layOutButtons();
        for (SetupButton button : mButtons) {
            mItems.add(new Item(button, (on, ring) -> button.setRing(ring)));
        }
        mFocus = mItems.size() - 1;
        if (focus != null) {
            focusOn(focus);
            mRoot.post(this::showFocused);  // once it has been laid out
        }
        drawFocus();
    }

    private void focusOn(View view) {
        for (int i = 0; i < mItems.size(); i++) {
            if (mItems.get(i).view == view) {
                mFocus = i;
            }
        }
    }

    /** Puts the focus back on the main button. */
    void focusMain() {
        mFocus = mItems.size() - 1;
        drawFocus();
    }

    /** A view of the page that the focus can go to; pressing it is a click. */
    void addItem(View view, BiConsumer<Boolean, Boolean> draw) {
        mItems.add(new Item(view, draw));
    }

    /** One row if there is room; else the note goes to the words, and the buttons take as many rows as they need. */
    private void layOutButtons() {
        mFitWidth = roomWidth();
        mFitHeight = roomHeight();
        int room = mFitWidth + 2 * SetupButton.margin(this);
        List<List<SetupButton>> rows = new ArrayList<>();
        int used = room;
        for (SetupButton button : mButtons) {
            button.measure(0, 0);
            if (used + button.getMeasuredWidth() > room) {
                rows.add(new ArrayList<>());
                used = 0;
            }
            rows.get(rows.size() - 1).add(button);
            used += button.getMeasuredWidth();
        }
        boolean noteFits = mNote != null && rows.size() == 1
                && room - used >= Math.min(textWidth(mNote), NOTE_LETTERS * sp(16)) + dp(21);
        if (mNote != null && !noteFits) {
            mBody.addView(mNote, matchWrap(10));
        }
        int height = 0;
        for (int i = 0; i < rows.size(); i++) {
            LinearLayout row = new LinearLayout(this);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setBaselineAligned(false);
            if (noteFits) {
                LinearLayout.LayoutParams params = weighted(1);
                params.setMarginStart(SetupButton.margin(this));
                params.setMarginEnd(dp(16));
                row.addView(mNote, params);
            }
            List<SetupButton> buttons = rows.get(i);
            for (int k = 0; k < buttons.size(); k++) {
                if (!noteFits && i == rows.size() - 1 && k == buttons.size() - 1) {
                    row.addView(new Space(this), new LinearLayout.LayoutParams(0, 1, 1));
                }
                row.addView(buttons.get(k));
            }
            mBottom.addView(row, matchWrap(0));
            row.measure(View.MeasureSpec.makeMeasureSpec(room, View.MeasureSpec.EXACTLY), 0);
            height += row.getMeasuredHeight();
        }
        mTitle.measure(View.MeasureSpec.makeMeasureSpec(mFitWidth, View.MeasureSpec.EXACTLY), 0);
        if (mFitHeight - height - mTitle.getMeasuredHeight() - dp(16) < dp(SCROLL_HEIGHT)) {
            mRoot.removeView(mTitle);
            LinearLayout.LayoutParams params = matchWrap(0);
            params.bottomMargin = dp(10);
            mBody.addView(mTitle, 0, params);
        }
    }

    private static int textWidth(TextView view) {
        return (int) Math.ceil(view.getPaint().measureText(view.getText().toString()));
    }

    int roomWidth() {
        int width = mRoot.getWidth() > 0 ? mRoot.getWidth() : getResources().getDisplayMetrics().widthPixels;
        return width - mRoot.getPaddingLeft() - mRoot.getPaddingRight();
    }

    private int roomHeight() {
        int height = mRoot.getHeight() > 0 ? mRoot.getHeight() : getResources().getDisplayMetrics().heightPixels;
        return height - mRoot.getPaddingTop() - mRoot.getPaddingBottom();
    }

    void addText(String words) {
        TextView view = text("", 17, TEXT);
        SpannableString marked = new SpannableString(words);
        Matcher names = FILE_NAME.matcher(words);
        while (names.find()) {
            marked.setSpan(new StyleSpan(Typeface.BOLD), names.start(), names.end(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        view.setText(marked);
        mBody.addView(view, matchWrap(0));
    }

    /** Smaller words under the others. */
    void addDim(String words) {
        if (!words.isEmpty()) {
            mBody.addView(text(words, 15, DIM), matchWrap(10));
        }
    }

    /** The line beside the buttons. */
    void addNote(String words) {
        if (!words.isEmpty()) {
            mNote = text(words, 15, DIM);
        }
    }

    void addButton(int text, boolean main, Runnable action) {
        addButton(getString(text), main, action);
    }

    SetupButton addButton(String text, boolean main, Runnable action) {
        SetupButton button = new SetupButton(this, text, main);
        button.setOnClickListener(view -> action.run());
        mButtons.add(button);
        return button;
    }

    private void addPlay() {
        addButton(R.string.mods_add, false, () -> mMods.openAdd());
        addButton(R.string.setup_play, true, this::play);
    }

    private void addModButtons() {
        addButton(R.string.setup_back, false, mMods::leaveAdd);
        addButton(R.string.mods_from_phone, false, () -> mMods.open(ModPages.Page.PICK));
    }

    private void addFromPhone() {
        addButton(fromPhoneWords(), false, this::openFolder);
    }

    private int fromPhoneWords() {
        return FolderJob.record(this) != null ? R.string.setup_from_phone_go_on : R.string.setup_from_phone;
    }

    /** Side by side; one under the other where they may be and large letters leave too little room. */
    LinearLayout columns(boolean canStack) {
        LinearLayout columns = new LinearLayout(this);
        columns.setGravity(Gravity.CENTER_VERTICAL);
        columns.setBaselineAligned(false);
        if (canStack && roomWidth() < 25 * sp(16)) {
            columns.setOrientation(LinearLayout.VERTICAL);
        }
        mBody.addView(columns, matchWrap(0));
        return columns;
    }

    void addColumn(LinearLayout columns, View column, float weight) {
        boolean first = columns.getChildCount() == 0;
        if (columns.getOrientation() == LinearLayout.VERTICAL) {
            columns.addView(column, matchWrap(first ? 0 : 14));
            return;
        }
        LinearLayout.LayoutParams params = weighted(weight);
        params.setMarginStart(first ? 0 : dp(22));
        columns.addView(column, params);
    }

    View steps(String[] steps) {
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        for (int i = 0; i < steps.length; i++) {
            LinearLayout row = new LinearLayout(this);
            row.addView(text((i + 1) + ".", 16, TEXT), new LinearLayout.LayoutParams(sp(22), -2));
            row.addView(text(steps[i], 16, TEXT), weighted(1));
            list.addView(row, matchWrap(i > 0 ? 8 : 0));
        }
        return list;
    }

    LinearLayout card() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(18), dp(12), dp(18), dp(12));
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(CARD);
        shape.setCornerRadius(dp(12));
        card.setBackground(shape);
        return card;
    }

    TextView text(String words, int size, int color) {
        TextView view = new TextView(this);
        view.setText(words);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, size);
        view.setTextColor(color);
        view.setLineSpacing(0, 1.12f);
        return view;
    }

    private static void setTextIfNew(TextView view, String words) {
        if (!words.contentEquals(view.getText())) {
            view.setText(words);
        }
    }

    private static String groupPin(String pin) {
        return pin.length() == 6 ? pin.substring(0, 3) + " " + pin.substring(3) : pin;
    }

    private void setMargins(WindowInsets insets) {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
        if (insets != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            DisplayCutout cutout = insets.getDisplayCutout();
            if (cutout != null) {
                left = cutout.getSafeInsetLeft();
                top = cutout.getSafeInsetTop();
                right = cutout.getSafeInsetRight();
                bottom = cutout.getSafeInsetBottom();
            }
        }
        int side = Math.max(dp(32), Math.max(left, right) + dp(14));
        mRoot.setPadding(side, Math.max(dp(18), top + dp(8)), side, Math.max(dp(14), bottom + dp(8)));
    }

    int dp(int size) {
        return Math.round(size * getResources().getDisplayMetrics().density);
    }

    int sp(int size) {
        return Math.round(
                TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, size, getResources().getDisplayMetrics()));
    }

    void addToPage(View view, int topMargin) {
        mBody.addView(view, matchWrap(topMargin));
    }

    LinearLayout.LayoutParams weighted(float weight) {
        return new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, weight);
    }

    LinearLayout.LayoutParams matchWrap(int topMargin) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(topMargin);
        return params;
    }

    /** One line in fixed-width letters, smaller when it would not fit. */
    private static final class CodeText extends TextView {
        private final float mSize;

        CodeText(Context context, String words, int size, float spacing) {
            super(context);
            mSize = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, size, getResources().getDisplayMetrics());
            setText(words);
            setTextColor(CODE);
            setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
            setLetterSpacing(spacing);
            setSingleLine();
        }

        @Override
        protected void onMeasure(int widthSpec, int heightSpec) {
            int room = View.MeasureSpec.getSize(widthSpec);
            setTextSize(TypedValue.COMPLEX_UNIT_PX, mSize);
            float needed = getPaint().measureText(getText().toString());
            if (needed > room) {
                setTextSize(TypedValue.COMPLEX_UNIT_PX, (float) Math.floor(mSize * room / needed));
            }
            super.onMeasure(widthSpec, heightSpec);
        }
    }

    private static final class Bar extends View {
        private final Paint mPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private float mPart;

        Bar(Context context) {
            super(context);
        }

        void setPart(float part) {
            float bounded = Math.max(0, Math.min(1, part));
            if (bounded != mPart) {
                mPart = bounded;
                invalidate();
            }
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float round = getHeight() / 2f;
            mPaint.setColor(BAR_EMPTY);
            canvas.drawRoundRect(0, 0, getWidth(), getHeight(), round, round, mPaint);
            if (mPart > 0) {
                mPaint.setColor(BAR);
                float end = Math.max(getHeight(), getWidth() * mPart);
                canvas.drawRoundRect(0, 0, end, getHeight(), round, round, mPaint);
            }
        }
    }

    // ---- controller, keys and touch ----

    static boolean hasController() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device != null && !device.isVirtual() && device.supportsSource(InputDevice.SOURCE_GAMEPAD)) {
                return true;
            }
        }
        return false;
    }

    private void drawFocus() {
        for (int i = 0; i < mItems.size(); i++) {
            mItems.get(i).draw.accept(i == mFocus, mShowFocus && i == mFocus);
        }
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN && mShowFocus) {
            mShowFocus = false;
            drawFocus();
        }
        return super.dispatchTouchEvent(event);
    }

    /** The left stick comes as D-pad keys too: Android makes them from stick moves that nobody takes. */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int key = event.getKeyCode();
        if (mMods.isTyping()) {
            boolean ends = key == KeyEvent.KEYCODE_BUTTON_B || key == KeyEvent.KEYCODE_ESCAPE
                    || key == KeyEvent.KEYCODE_ENTER || key == KeyEvent.KEYCODE_NUMPAD_ENTER;
            if (ends && isWholePress(event)) {
                mMods.endTyping();
            }
            return ends || super.dispatchKeyEvent(event);
        }
        switch (key) {
            case KeyEvent.KEYCODE_DPAD_LEFT:
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_DPAD_RIGHT:
            case KeyEvent.KEYCODE_DPAD_DOWN:
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    moveFocus(key);
                }
                return true;
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
                if (isWholePress(event) && !mItems.isEmpty()) {
                    mItems.get(mFocus).view.performClick();
                }
                return true;
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BACK:
            case KeyEvent.KEYCODE_ESCAPE:
                if (isWholePress(event)) {
                    goBack();
                }
                return true;
            default:
                return super.dispatchKeyEvent(event);
        }
    }

    /** True when a key pressed on this very screen comes up: not one held since the screen before it. */
    private boolean isWholePress(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            if (event.getRepeatCount() == 0) {
                mKeyDown = event.getKeyCode();
            }
            return false;
        }
        boolean whole = mKeyDown == event.getKeyCode() && !event.isCanceled();
        mKeyDown = 0;
        return whole;
    }

    private void moveFocus(int key) {
        boolean back = key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_UP;
        boolean vertical = key == KeyEvent.KEYCODE_DPAD_UP || key == KeyEvent.KEYCODE_DPAD_DOWN;
        int beside = Math.max(0, Math.min(mItems.size() - 1, mFocus + (back ? -1 : 1)));
        int next = vertical && hasItemsInPage() ? itemAbove(back) : beside;
        boolean staysInPage = next != mFocus && next < mItems.size() - mButtons.size();
        if (vertical && !staysInPage && mScroll != null && mScroll.canScrollVertically(back ? -1 : 1)) {
            mScroll.smoothScrollBy(0, (back ? -1 : 1) * dp(80));
        } else if (mShowFocus) {
            mFocus = next;
        }
        mShowFocus = true;
        drawFocus();
        if (staysInPage) {
            showFocused();
        }
    }

    private boolean hasItemsInPage() {
        return mItems.size() > mButtons.size();
    }

    private void showFocused() {
        if (mFocus >= 0 && mFocus < mItems.size() - mButtons.size()) {
            View view = mItems.get(mFocus).view;
            view.requestRectangleOnScreen(new Rect(0, 0, view.getWidth(), view.getHeight()));
        }
    }

    /** The nearest item over the focus, or under it; the focus itself when there is none. */
    private int itemAbove(boolean above) {
        if (mItems.isEmpty()) {
            return mFocus;
        }
        int[] from = middle(mItems.get(mFocus).view);
        int half = mItems.get(mFocus).view.getHeight() / 2;
        int nearest = mFocus;
        long least = Long.MAX_VALUE;
        for (int i = 0; i < mItems.size(); i++) {
            int[] to = middle(mItems.get(i).view);
            int down = above ? from[1] - to[1] : to[1] - from[1];
            long far = 4L * down + Math.abs(to[0] - from[0]);
            if (down > half && far < least) {
                nearest = i;
                least = far;
            }
        }
        return nearest;
    }

    private static int[] middle(View view) {
        int[] at = new int[2];
        view.getLocationInWindow(at);
        return new int[] {at[0] + view.getWidth() / 2, at[1] + view.getHeight() / 2};
    }
}
