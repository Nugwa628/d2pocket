package com.d2pocket.app;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Paint;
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
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** The screen that gets the game files: from the player's PC, or from a folder on the phone (FolderPages). */
public class SetupActivity extends Activity {
    private static final int BACKGROUND = 0xFF0D0A08;
    private static final int CARD = 0xFF1A130D;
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
    private static final int NOTE_LETTERS = 12;    // room for a note beside the buttons; with less it goes to the words
    private static final int SCROLL_HEIGHT = 130;  // and the words at least this under a title that stays
    private static final Pattern FILE_NAME = Pattern.compile("\\w+\\.mpq", Pattern.CASE_INSENSITIVE);

    /** STATUS shows the server's state and STOP_COPYING lies over it; in FOLDER the server is stopped. */
    private enum Page { STATUS, STOP_COPYING, FOLDER }

    // The newest one: an older one that is still being destroyed must not stop its server.
    private static SetupActivity sCurrent;

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mPoll = new Runnable() {
        @Override
        public void run() {
            showStatus();
            mHandler.postDelayed(this, POLL_MS);
        }
    };

    private final FolderPages mFolder = new FolderPages(this);
    private Page mPage = Page.STATUS;
    private PhoneSetup.Status mStatus;
    private boolean mVisible;
    private Uri mPicked;  // waits for the game to be closed
    private int mPickedFor;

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

    private final List<SetupButton> mButtons = new ArrayList<>();
    private int mFocus;
    private boolean mShowFocus;
    private int mKeyDown;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        sCurrent = this;
        AppSupport.exportStoragePaths(this);
        PhoneSetup.loadLibraries();
        if (savedInstanceState != null && savedInstanceState.getBoolean("folder")) {
            mPage = Page.FOLDER;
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

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putBoolean("folder", mPage == Page.FOLDER);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request >= PICK_FOLDER && request <= PICK_MOD_FILE && result == RESULT_OK && data != null
                && data.getData() != null) {
            mPicked = data.getData();
            mPickedFor = request;
            FolderJob.takeGrant(this, mPicked);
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
            close();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            AppSupport.applyImmersiveFullscreen(getWindow());
        }
    }

    private void enter() {
        mHandler.removeCallbacks(mPoll);
        if (!OpenLock.tryHold(this)) {
            mStatus = null;
            showGameIsOpen();
            return;
        }
        if (mPicked != null) {
            Uri picked = mPicked;
            mPicked = null;
            if (mPickedFor == PICK_FOLDER) {
                FolderJob.choose(this, picked);
            } else {
                FolderJob.chooseMod(this, picked, mPickedFor == PICK_MOD_FILE);
            }
        }
        if (mPage == Page.FOLDER || FolderJob.current() != null) {
            openFolder();
            return;
        }
        FolderJob.releaseGrants(this);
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
        for (SetupButton button : mButtons) {
            button.setClickable(false);
        }
        mButtons.clear();
        mStatus = null;
        mHandler.postDelayed(mPoll, POLL_MS);
        new Thread(() -> {
            PhoneSetup.stopAndWait();
            mHandler.post(() -> {
                if (mVisible && !isFinishing()) {
                    enter();
                }
            });
        }, "stop").start();
    }

    private void startServer() {
        PhoneSetup.startServer(AppSupport.dataDir(this), AppSupport.sharedDir(this), false);
    }

    static String saveDir(Context context) {
        return new File(AppSupport.sharedDir(context), "Save").getAbsolutePath();
    }

    static String backupDir(Context context) {
        return new File(AppSupport.sharedDir(context), "Save backup").getAbsolutePath();
    }

    /** Stops what writes files and lets the game in, at once: onDestroy can come much later. */
    private void close() {
        mHandler.removeCallbacks(mPoll);
        mStatus = null;
        FolderJob.end(this);
        PhoneSetup.stopSoon();
        PhoneSetup.stopAndWait();
        PhoneSetup.folderEnd();
        OpenLock.release();
    }

    private void leave() {
        close();
        finish();
    }

    void play() {
        close();
        startActivity(new Intent(this, D2PocketActivity.class).putExtras(getIntent()));
        finish();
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
        FolderJob.end(this);
        mPage = Page.STATUS;
        enter();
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
        // A stub, W4's to fill: nothing opens a page for mods yet.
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
        if (mPage == Page.FOLDER) {
            mFolder.goBack();
        } else if (mPage != Page.STATUS) {
            goTo(Page.STATUS);
        } else if (mStatus != null && mStatus.state.equals(PhoneSetup.COPYING)) {
            goTo(Page.STOP_COPYING);
        } else {
            leave();
        }
    }

    // ---- the screens ----

    /** Draws the page anew though its words are the same. */
    private void showAgain() {
        mShown = "";
        if (mPage == Page.FOLDER || mStatus != null || PhoneSetup.isStopping()) {
            showStatus();
        } else {
            showGameIsOpen();
        }
    }

    private void showStatus() {
        if (mPage == Page.FOLDER) {
            mFolder.show();
            return;
        }
        if (PhoneSetup.isStopping()) {
            if (begin(getString(R.string.setup_one_moment))) {
                end();
            }
            return;
        }
        mStatus = PhoneSetup.status();
        boolean copying = mStatus.state.equals(PhoneSetup.COPYING);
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
        } else if (mStatus.state.equals(PhoneSetup.WAITING)) {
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
        addFromPhone();
        if (mStatus.haveAll) {
            addButton(R.string.setup_play, true, this::play);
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
        if (!state.equals(PhoneSetup.READY)) {
            addFromPhone();
        }
        if (state.equals(PhoneSetup.READY) || (state.equals(PhoneSetup.NO_NETWORK) && mStatus.haveAll)) {
            addButton(R.string.setup_play, true, this::play);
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
        layOutButtons();
        mFocus = mButtons.size() - 1;  // the main button is always the last
        drawFocus();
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

    private int roomWidth() {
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

    void addButton(String text, boolean main, Runnable action) {
        SetupButton button = new SetupButton(this, text, main);
        button.setOnClickListener(view -> action.run());
        mButtons.add(button);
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

    private int dp(int size) {
        return Math.round(size * getResources().getDisplayMetrics().density);
    }

    private int sp(int size) {
        return Math.round(
                TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, size, getResources().getDisplayMetrics()));
    }

    private LinearLayout.LayoutParams weighted(float weight) {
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

    private static boolean hasController() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device != null && !device.isVirtual() && device.supportsSource(InputDevice.SOURCE_GAMEPAD)) {
                return true;
            }
        }
        return false;
    }

    private void drawFocus() {
        for (int i = 0; i < mButtons.size(); i++) {
            mButtons.get(i).setRing(mShowFocus && i == mFocus);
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
                if (isWholePress(event) && !mButtons.isEmpty()) {
                    mButtons.get(mFocus).performClick();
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
        if (vertical && mScroll != null && mScroll.canScrollVertically(back ? -1 : 1)) {
            mScroll.smoothScrollBy(0, (back ? -1 : 1) * dp(80));
        } else if (mShowFocus) {
            mFocus = Math.max(0, Math.min(mButtons.size() - 1, mFocus + (back ? -1 : 1)));
        }
        mShowFocus = true;
        drawFocus();
    }
}
