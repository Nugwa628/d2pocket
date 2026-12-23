package com.d2pocket.app;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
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

/** The screen that gets the game files from the player's PC: it draws PhoneSetup's status and runs its server. */
public class SetupActivity extends Activity {
    private static final int BACKGROUND = 0xFF0D0A08;
    private static final int CARD = 0xFF1A130D;
    private static final int TITLE = 0xFFFFE8AB;
    private static final int TEXT = 0xFFEDDEBA;
    private static final int DIM = 0xFFB9A57E;
    private static final int CODE = 0xFFFFF3D0;
    private static final int BAR = 0xFFC9AB70;
    private static final int BAR_EMPTY = 0xFF2B2118;
    private static final int WRONG = 0xFFFF9B7A;

    private static final long POLL_MS = 250;
    private static final Pattern FILE_NAME = Pattern.compile("\\w+\\.mpq", Pattern.CASE_INSENSITIVE);

    /** STATUS shows the server's state; the others lie over it until the player goes back. */
    private enum Page { STATUS, STOP_COPYING, COPY_YOURSELF, ALL_HERE }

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

    private String mDataDir;
    private Page mPage = Page.STATUS;
    private PhoneSetup.Status mStatus;
    private List<PhoneSetup.GameFile> mFiles;
    private boolean mChecked;  // the player asked: say what is wrong with mFiles

    private LinearLayout mRoot;
    private ScrollView mScroll;
    private LinearLayout mBody;
    private LinearLayout mBottom;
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
        mDataDir = AppSupport.dataDir(this);
        if (savedInstanceState != null) {
            mPage = Page.values()[savedInstanceState.getInt("page")];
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
        setContentView(mRoot);
        AppSupport.applyImmersiveFullscreen(getWindow());
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putInt("page", mPage.ordinal());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
    }

    @Override
    protected void onStart() {
        super.onStart();
        mShowFocus = hasController();
        enter();
    }

    @Override
    protected void onStop() {
        super.onStop();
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
        PhoneSetup.setForeground(true);
        String state = PhoneSetup.status().state;
        if (state.equals(PhoneSetup.STOPPED) || state.equals(PhoneSetup.LOCKED)) {
            startServer();
        }
        mPoll.run();
    }

    private void startServer() {
        String save = new File(getFilesDir(), "Diablo II/Save").getAbsolutePath();
        String backup = new File(getFilesDir(), "Diablo II/Save backup").getAbsolutePath();
        PhoneSetup.start(mDataDir, save, backup);
    }

    /** Stops the server and lets the game in, at once: onDestroy can come much later. */
    private void close() {
        mHandler.removeCallbacks(mPoll);
        if (mStatus != null) {
            PhoneSetup.stop();
            mStatus = null;
        }
        OpenLock.release();
    }

    private void leave() {
        close();
        finish();
    }

    private void play() {
        close();
        startActivity(new Intent(this, D2PocketActivity.class).putExtras(getIntent()));
        finish();
    }

    private void goTo(Page page) {
        mPage = page;
        showStatus();
    }

    private void goBack() {
        if (mPage != Page.STATUS) {
            goTo(Page.STATUS);
        } else if (mStatus != null && mStatus.state.equals(PhoneSetup.COPYING)) {
            goTo(Page.STOP_COPYING);
        } else {
            leave();
        }
    }

    private void openCopyYourself() {
        mFiles = null;
        mChecked = false;
        goTo(Page.COPY_YOURSELF);
    }

    private void checkFiles() {
        mFiles = PhoneSetup.checkFiles(mDataDir);
        mChecked = true;
        goTo(PhoneSetup.hasAllFiles(mDataDir) ? Page.ALL_HERE : Page.COPY_YOURSELF);
    }

    // ---- the screens ----

    private void showStatus() {
        mStatus = PhoneSetup.status();
        boolean copying = mStatus.state.equals(PhoneSetup.COPYING);
        // Files from the PC win over the pages about doing it by hand; an answered question goes away.
        if (copying ? mPage != Page.STOP_COPYING : mPage == Page.STOP_COPYING) {
            mPage = Page.STATUS;
        }
        switch (mPage) {
            case STOP_COPYING:
                showStopCopying();
                break;
            case COPY_YOURSELF:
                showCopyYourself();
                break;
            case ALL_HERE:
                showAllHere();
                break;
            default:
                if (copying) {
                    showCopying();
                } else if (mStatus.state.equals(PhoneSetup.WAITING)) {
                    showWaiting();
                } else {
                    showMessage();
                }
        }
    }

    private void showWaiting() {
        if (!begin(mStatus.title, String.join("\n", mStatus.steps), mStatus.note, mStatus.address, mStatus.pin,
                String.valueOf(mStatus.haveAll))) {
            return;
        }
        LinearLayout columns = columns();
        columns.addView(steps(mStatus.steps), weighted(1));

        LinearLayout card = card();
        card.addView(text(getString(R.string.setup_address), 14, DIM));
        card.addView(new CodeText(this, mStatus.address, 24, 0), matchWrap(2));
        if (!mStatus.pin.isEmpty()) {
            card.addView(text(getString(R.string.setup_pin), 14, DIM), matchWrap(10));
            TextView pin = new CodeText(this, groupPin(mStatus.pin), 34, 0.14f);
            pin.setContentDescription(String.join(" ", mStatus.pin.split("")));
            card.addView(pin, matchWrap(2));
        }
        columns.addView(card, cardParams());

        addNote(mStatus.note);
        addPlayOrFilesHere();
        end();
    }

    private void showCopying() {
        if (begin(mStatus.title, mStatus.note)) {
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
            addNote(mStatus.note);
            addButton(R.string.setup_cancel, false, PhoneSetup::cancel);
            end();
        }
        setTextIfNew(mCurrent, mStatus.current);
        setTextIfNew(mCount, getString(R.string.setup_count, mStatus.done, mStatus.count));
        setTextIfNew(mAmount, mStatus.progress);
        mBar.setPart(mStatus.totalBytes > 0 ? (float) mStatus.bytes / mStatus.totalBytes : 0);
    }

    /** Every state that has only words and buttons. */
    private void showMessage() {
        String state = mStatus.state;
        if (!begin(mStatus.title, state, mStatus.text, mStatus.note, String.valueOf(mStatus.haveAll))) {
            return;
        }
        addText(mStatus.text);
        if (!mStatus.note.isEmpty()) {
            mBody.addView(text(mStatus.note, 15, DIM), matchWrap(10));
        }
        if (state.equals(PhoneSetup.READY)) {
            addSpace();
            addButton(R.string.setup_play, true, this::play);
        } else if (state.equals(PhoneSetup.LOCKED) || state.equals(PhoneSetup.STOPPED)) {
            addSpace();
            addButton(R.string.setup_start_again, true, this::startServer);
        } else if (state.equals(PhoneSetup.NO_NETWORK)) {
            addSpace();
            addPlayOrFilesHere();
        } else {
            addButton(R.string.setup_files_here, false, this::openCopyYourself);
            addSpace();
            addButton(R.string.setup_send_again, true, PhoneSetup::sendAgain);
        }
        end();
    }

    private void showStopCopying() {
        if (!begin(getString(R.string.setup_stop_title))) {
            return;
        }
        addText(getString(R.string.setup_stop_text));
        addButton(R.string.setup_stop, false, () -> {
            PhoneSetup.cancel();
            goTo(Page.STATUS);
        });
        addSpace();
        addButton(R.string.setup_keep_copying, true, () -> goTo(Page.STATUS));
        end();
    }

    private void showAllHere() {
        if (!begin(getString(R.string.setup_all_here_title))) {
            return;
        }
        addText(getString(R.string.setup_all_here_text));
        addSpace();
        addButton(R.string.setup_play, true, this::play);
        end();
    }

    private void showGameIsOpen() {
        mPage = Page.STATUS;
        if (!begin(getString(R.string.setup_game_open_title))) {
            return;
        }
        addText(getString(R.string.setup_game_open_text));
        addSpace();
        addButton(R.string.setup_try_again, true, this::enter);
        end();
    }

    private void showCopyYourself() {
        if (mFiles == null) {
            mFiles = PhoneSetup.checkFiles(mDataDir);
        }
        StringBuilder states = new StringBuilder(String.valueOf(mChecked));
        for (PhoneSetup.GameFile file : mFiles) {
            states.append(' ').append(file.state);
        }
        if (!begin(getString(R.string.setup_copy_title), states.toString())) {
            return;
        }
        LinearLayout columns = columns();
        columns.addView(steps(new String[] {
            getString(R.string.setup_copy_step1),
            getString(R.string.setup_copy_step2, getPackageName()),
            getString(R.string.setup_copy_step3),
        }), weighted(1));

        List<String> needed = new ArrayList<>();
        List<String> optional = new ArrayList<>();
        List<String> missing = new ArrayList<>();
        List<String> damaged = new ArrayList<>();
        for (PhoneSetup.GameFile file : mFiles) {
            if (file.optional) {
                optional.add(file.name);
                continue;
            }
            needed.add(file.name);
            if (file.isDamaged()) {
                damaged.add(file.name);
            } else if (!file.isWhole()) {
                missing.add(file.name);
            }
        }
        LinearLayout card = card();
        if (mChecked) {
            addNames(card, R.string.setup_missing, missing);
            addNames(card, R.string.setup_damaged, damaged);
        } else {
            addNames(card, 0, needed);
            String videos = getString(R.string.setup_copy_optional, String.join(", ", optional));
            card.addView(text(videos, 13, DIM), matchWrap(8));
        }
        LinearLayout.LayoutParams params = weighted(0.95f);
        params.setMarginStart(dp(22));
        columns.addView(card, params);

        addButton(R.string.setup_back, false, () -> goTo(Page.STATUS));
        TextView note = addNote(getString(mChecked ? R.string.setup_copy_rest : R.string.setup_copy_note));
        ((LinearLayout.LayoutParams) note.getLayoutParams()).setMarginStart(dp(16));
        addButton(R.string.setup_check_again, true, this::checkFiles);
        end();
    }

    /** File names, two in a row, under a heading if there is one. */
    private void addNames(LinearLayout card, int heading, List<String> names) {
        if (heading != 0 && !names.isEmpty()) {
            card.addView(text(getString(heading), 14, WRONG), matchWrap(card.getChildCount() > 0 ? 8 : 0));
        }
        for (int i = 0; i < names.size(); i += 2) {
            LinearLayout row = new LinearLayout(this);
            for (int k = i; k < i + 2; k++) {
                TextView name = text(k < names.size() ? names.get(k) : "", 13, CODE);
                name.setTypeface(Typeface.MONOSPACE);
                row.addView(name, weighted(1));
            }
            card.addView(row, matchWrap(3));
        }
    }

    // ---- the parts ----

    /** Clears the screen for these words; false when they are what it shows already. */
    private boolean begin(String title, String... rest) {
        String shown = mPage + "\n" + title + "\n" + String.join("\n", rest);
        if (shown.equals(mShown)) {
            return false;
        }
        mShown = shown;
        mKeyDown = 0;
        mButtons.clear();
        mRoot.removeAllViews();

        TextView titleView = text(title, 23, TITLE);
        titleView.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        mRoot.addView(titleView);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            titleView.setAccessibilityHeading(true);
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
        mBottom.setGravity(Gravity.CENTER_VERTICAL);
        mBottom.setMinimumHeight(dp(56));
        // The ring's room lies outside the margins, so that the buttons line up with the text.
        LinearLayout.LayoutParams bottom = matchWrap(0);
        bottom.leftMargin = bottom.rightMargin = -SetupButton.margin(this);
        mRoot.addView(mBottom, bottom);
        mRoot.setClipToPadding(false);
        return true;
    }

    private void end() {
        mFocus = mButtons.size() - 1;  // the main button is always the last
        drawFocus();
    }

    private void addText(String words) {
        TextView view = text("", 17, TEXT);
        SpannableString marked = new SpannableString(words);
        Matcher names = FILE_NAME.matcher(words);
        while (names.find()) {
            marked.setSpan(new StyleSpan(Typeface.BOLD), names.start(), names.end(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        view.setText(marked);
        mBody.addView(view, matchWrap(0));
    }

    private TextView addNote(String words) {
        TextView view = text(words, 15, DIM);
        LinearLayout.LayoutParams params = weighted(1);
        params.setMarginStart(SetupButton.margin(this));
        params.setMarginEnd(dp(16));
        mBottom.addView(view, params);
        return view;
    }

    private void addSpace() {
        mBottom.addView(new Space(this), new LinearLayout.LayoutParams(0, 1, 1));
    }

    private void addButton(int text, boolean main, Runnable action) {
        SetupButton button = new SetupButton(this, getString(text), main);
        button.setOnClickListener(view -> action.run());
        mButtons.add(button);
        mBottom.addView(button);
    }

    private void addPlayOrFilesHere() {
        if (mStatus.haveAll) {
            addButton(R.string.setup_play, true, this::play);
        } else {
            addButton(R.string.setup_files_here, false, this::openCopyYourself);
        }
    }

    private LinearLayout columns() {
        LinearLayout columns = new LinearLayout(this);
        columns.setGravity(Gravity.CENTER_VERTICAL);
        columns.setBaselineAligned(false);
        mBody.addView(columns, matchWrap(0));
        return columns;
    }

    private View steps(String[] steps) {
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

    private LinearLayout card() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(18), dp(12), dp(18), dp(12));
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(CARD);
        shape.setCornerRadius(dp(12));
        card.setBackground(shape);
        return card;
    }

    private LinearLayout.LayoutParams cardParams() {
        LinearLayout.LayoutParams params = weighted(1.15f);
        params.setMarginStart(dp(22));
        return params;
    }

    private TextView text(String words, int size, int color) {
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

    private LinearLayout.LayoutParams matchWrap(int topMargin) {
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
