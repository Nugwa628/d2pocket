package com.d2pocket.app;

import android.content.ContentResolver;
import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.text.Editable;
import android.text.InputType;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.TextWatcher;
import android.text.style.AbsoluteSizeSpan;
import android.text.style.ForegroundColorSpan;
import android.text.style.TypefaceSpan;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.Space;
import android.widget.TextView;

import java.io.IOException;
import java.io.InputStream;
import java.time.LocalDate;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.zip.CRC32;

/** The setup screen's pages for mods: choosing the game, the list, adding and removing. */
final class ModPages {
    /**
     * PICK asks for a folder or a file on the phone. FOUND asks for the name of the mod that came in
     * (PhoneSetup.modIncoming). REFUSED shows a folder job's words, or others that end with OK.
     */
    enum Page { CHOOSE, MODS, ADD, PICK, FOUND, REFUSED, REMOVE }

    /** Where Back leads from adding a mod. */
    private enum Way { FILES, MODS, GAME }

    private static final int CARD_BORDER = 0xFF32261A;
    private static final int CARD_ON = 0xFF251910;
    private static final int CARD_BORDER_ON = 0xFFE3BD74;
    private static final int FIELD_BORDER = 0xFF6D5736;
    private static final int NAME = 0xFFF8EBC8;
    private static final int RING = 0xFFFFF3D0;
    private static final int CARD_GAP = 14;

    private final SetupActivity mScreen;
    private Page mPage = Page.CHOOSE;
    private Way mWay = Way.FILES;
    private String mGame;          // to be removed or backed up; on CHOOSE the one that was just added
    private boolean mBackedUp;
    private boolean mNoPicker;
    private String mName;          // as typed so far; null: the suggestion
    private String mProblem = "";  // what adding it said
    private String mTitle = "";    // REFUSED
    private String mText = "";
    private String mNote = "";
    private Page mNext = Page.ADD;

    private List<PhoneSetup.Game> mGames;     // read anew each time a page opens
    private PhoneSetup.Incoming mIncoming;
    private NameField mField;
    private boolean mTyping;

    ModPages(SetupActivity screen) {
        mScreen = screen;
    }

    void save(Bundle state) {
        state.putString("modsPage", mPage.name());
        state.putString("modsWay", mWay.name());
        state.putString("modsGame", mGame);
        state.putBoolean("modsBackedUp", mBackedUp);
        state.putString("modsName", mName);
        state.putString("modsProblem", mProblem);
        state.putString("modsTitle", mTitle);
        state.putString("modsText", mText);
        state.putString("modsNote", mNote);
        state.putString("modsNext", mNext.name());
    }

    /** False when it is another version's; then nothing is taken from it. */
    boolean restore(Bundle state) {
        Page page = SetupActivity.stored(Page.class, state, "modsPage");
        Way way = SetupActivity.stored(Way.class, state, "modsWay");
        Page next = SetupActivity.stored(Page.class, state, "modsNext");
        if (page == null || way == null || next == null) {
            return false;
        }
        mPage = page;
        mWay = way;
        mGame = state.getString("modsGame");
        mBackedUp = state.getBoolean("modsBackedUp");
        mName = state.getString("modsName");
        mProblem = state.getString("modsProblem", "");
        mTitle = state.getString("modsTitle", "");
        mText = state.getString("modsText", "");
        mNote = state.getString("modsNote", "");
        mNext = next;
        return true;
    }

    // ---- between the pages ----

    /** ADD is the server's page in SetupActivity, unless a mod is here that waits for its name. */
    void open(Page page) {
        if (page == Page.REFUSED) {
            PhoneSetup.Status status = PhoneSetup.folderStatus();
            say(status.title, status.text, status.note, Page.ADD);
            return;
        }
        if (page == Page.FOUND || (page == Page.ADD && hasIncoming())) {
            mName = null;
            mProblem = "";
            go(Page.FOUND);
        } else if (page == Page.ADD) {
            endTyping();
            mScreen.openServer(true);
        } else {
            go(page);
        }
    }

    /** "Add a mod" on the page of the files. */
    void openAdd() {
        mWay = Way.FILES;
        open(Page.ADD);
    }

    /** menu: the title menu's "Mods"; else a start that needs a choice. */
    void openFromGame(boolean menu) {
        refresh();
        mGame = null;
        if (hasInstalled()) {
            go(Page.CHOOSE);
        } else if (games().size() > 1) {
            go(Page.MODS);
        } else if (menu) {
            mWay = Way.GAME;
            open(Page.ADD);
        } else {
            mScreen.openServer(false);
        }
    }

    /** False when there is only Diablo II. */
    boolean askForGame() {
        refresh();
        if (!hasInstalled()) {
            return false;
        }
        mGame = null;
        go(Page.CHOOSE);
        return true;
    }

    /** Whether a mod is installed now. */
    boolean hasMod() {
        refresh();
        return hasInstalled();
    }

    void sayNotStarted() {
        say(mScreen.getString(R.string.mods_not_started_title), mScreen.getString(R.string.mods_not_started_text), "",
                hasInstalled() ? Page.CHOOSE : Page.MODS);
    }

    /** Back from adding a mod; what came in of it stays. */
    void leaveAdd() {
        switch (mWay) {
            case FILES:
                mScreen.openServer(false);
                break;
            case MODS:
                go(Page.MODS);
                break;
            case GAME:
                leaveList();
                break;
        }
    }

    /** The server's task is no mod any more. */
    void forgetWay() {
        mWay = Way.FILES;
    }

    boolean isChoice() {
        return mPage == Page.CHOOSE || mPage == Page.MODS;
    }

    /** On the others a PC may go on. */
    boolean isWithoutServer() {
        return mPage == Page.CHOOSE || mPage == Page.MODS || mPage == Page.REMOVE;
    }

    void refresh() {
        mGames = null;
        mIncoming = null;
    }

    void goBack() {
        switch (mPage) {
            case CHOOSE:
                mScreen.leave();
                break;
            case MODS:
                leaveList();
                break;
            case PICK:
                open(Page.ADD);
                break;
            case REFUSED:
                goOn();
                break;
            case REMOVE:
                go(Page.MODS);
                break;
            default:
                leaveAdd();
        }
    }

    private void go(Page page) {
        FolderJob.end(mScreen);
        endTyping();
        mPage = page;
        mNoPicker = false;
        refresh();
        mScreen.showMods();
    }

    /** Words that end with OK, which leads to next. */
    private void say(String title, String text, String note, Page next) {
        mTitle = title;
        mText = text;
        mNote = note;
        mNext = next;
        go(Page.REFUSED);
    }

    private void goOn() {
        open(mNext);
    }

    private void leaveList() {
        refresh();
        if (hasInstalled()) {
            mGame = null;
            go(Page.CHOOSE);
        } else if (!PhoneSetup.hasAllFiles(dataDir())) {
            mScreen.openServer(false);
        } else if (mScreen.isVisible()) {
            mScreen.start(PhoneSetup.DIABLO_2);
        } else {
            go(Page.MODS);
        }
    }

    // ---- what is on the phone ----

    private String dataDir() {
        return AppSupport.dataDir(mScreen);
    }

    private String sharedDir() {
        return AppSupport.sharedDir(mScreen);
    }

    private List<PhoneSetup.Game> games() {
        if (mGames == null) {
            mGames = PhoneSetup.games(dataDir(), sharedDir());
        }
        return mGames;
    }

    private boolean hasInstalled() {
        for (PhoneSetup.Game game : games()) {
            if (!game.id.isEmpty() && game.installed) {
                return true;
            }
        }
        return false;
    }

    private PhoneSetup.Game game(String id) {
        for (PhoneSetup.Game game : games()) {
            if (game.id.equals(id)) {
                return game;
            }
        }
        return null;
    }

    private boolean hasIncoming() {
        mIncoming = PhoneSetup.modIncoming(dataDir(), sharedDir());
        return mIncoming.state.equals(PhoneSetup.Incoming.FOUND) || mIncoming.state.equals(PhoneSetup.Incoming.ADDING);
    }

    // ---- the pages ----

    void show() {
        switch (mPage) {
            case CHOOSE:
                showChoose();
                break;
            case MODS:
                showMods();
                break;
            case PICK:
                showPick();
                break;
            case FOUND:
                showFound();
                break;
            case REFUSED:
                showWords();
                break;
            case REMOVE:
                showRemove();
                break;
            default:
                throw new IllegalStateException("the server's page");
        }
    }

    private void showChoose() {
        if (!begin(R.string.mods_choose_title)) {
            return;
        }
        List<PhoneSetup.Game> games = new ArrayList<>();
        PhoneSetup.Game chosen = game("");
        for (PhoneSetup.Game game : games()) {
            if (!game.installed) {
                continue;
            }
            games.add(game.playedLast ? 0 : games.size(), game);
            if (game.id.equals(mGame) || (game(mGame) == null && game.playedLast && !game.starting)) {
                chosen = game;
            }
        }
        int room = mScreen.roomWidth() + mScreen.dp(CARD_GAP);
        int least = Math.max(mScreen.dp(220), mScreen.sp(190)) + mScreen.dp(CARD_GAP);
        int inRow = Math.max(1, Math.min(games.size(), room / least));
        Card focus = null;
        LinearLayout row = null;
        for (int i = 0; i < games.size(); i++) {
            if (i % inRow == 0) {
                row = new LinearLayout(mScreen);
                mScreen.addToPage(row, i == 0 ? 0 : CARD_GAP);
            }
            PhoneSetup.Game game = games.get(i);
            Card card = new Card(mScreen, words(game));
            card.setOnClickListener(view -> mScreen.start(game.id.isEmpty() ? PhoneSetup.DIABLO_2 : game.id));
            LinearLayout.LayoutParams params = mScreen.weighted(1);
            params.height = ViewGroup.LayoutParams.MATCH_PARENT;
            params.setMarginStart(i % inRow == 0 ? 0 : mScreen.dp(CARD_GAP));
            row.addView(card, params);
            mScreen.addItem(card, card::setLook);
            if (game == chosen) {
                focus = card;
            }
        }
        for (int i = games.size(); i % inRow != 0; i++) {
            LinearLayout.LayoutParams params = mScreen.weighted(1);
            params.setMarginStart(mScreen.dp(CARD_GAP));
            row.addView(new Space(mScreen), params);
        }
        mScreen.addNote(mScreen.getString(R.string.mods_choose_note));
        mScreen.addButton(R.string.mods_title, false, () -> go(Page.MODS));
        mScreen.end(focus);
    }

    private CharSequence words(PhoneSetup.Game game) {
        String last = game.starting ? mScreen.getString(R.string.mods_did_not_start)
                : game.playedLast ? mScreen.getString(R.string.mods_played_last)
                : game.id.isEmpty() ? mScreen.getString(R.string.mods_expansion) : "";
        SpannableStringBuilder words = new SpannableStringBuilder();
        add(words, game.name, 19, NAME);
        words.setSpan(new TypefaceSpan("sans-serif-medium"), 0, words.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        add(words, "\n" + characters(game), 16, SetupActivity.TEXT);
        if (!last.isEmpty()) {
            add(words, "\n" + last, 14, game.starting ? SetupActivity.WRONG : SetupActivity.DIM);
        }
        return words;
    }

    private void add(SpannableStringBuilder words, String more, int size, int color) {
        int start = words.length();
        words.append(more);
        words.setSpan(new AbsoluteSizeSpan(mScreen.sp(size)), start, words.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        words.setSpan(new ForegroundColorSpan(color), start, words.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
    }

    private String characters(PhoneSetup.Game game) {
        return game.characters == 0 ? mScreen.getString(R.string.mods_no_characters)
                : mScreen.getResources().getQuantityString(R.plurals.mods_characters, game.characters, game.characters);
    }

    private void showMods() {
        if (!begin(R.string.mods_title)) {
            return;
        }
        int rows = 0;
        for (PhoneSetup.Game game : games()) {
            if (!game.id.isEmpty()) {
                mScreen.addToPage(row(game), rows++ == 0 ? 0 : 10);
            }
        }
        if (rows == 0) {
            mScreen.addText(mScreen.getString(R.string.mods_none));
        }
        mScreen.addButton(R.string.setup_back, false, this::leaveList);
        mScreen.addButton(R.string.mods_add, true, () -> {
            mWay = Way.MODS;
            open(Page.ADD);
        });
        mScreen.end();
    }

    private View row(PhoneSetup.Game game) {
        LinearLayout words = new LinearLayout(mScreen);
        words.setOrientation(LinearLayout.VERTICAL);
        words.addView(mScreen.text(game.name, 18, NAME));
        if (game.installed) {
            words.addView(mScreen.text(mScreen.getString(R.string.mods_row, characters(game), game.size), 15,
                    SetupActivity.DIM), mScreen.matchWrap(2));
        } else {
            words.addView(mScreen.text(characters(game), 15, SetupActivity.DIM), mScreen.matchWrap(2));
            words.addView(mScreen.text(mScreen.getString(R.string.mods_files_missing), 15, SetupActivity.WRONG),
                    mScreen.matchWrap(2));
        }
        List<SetupButton> buttons = new ArrayList<>();
        if (game.characters > 0) {
            buttons.add(rowButton(R.string.mods_back_up, game, () -> backUp(game)));
        }
        buttons.add(rowButton(R.string.mods_remove, game, () -> {
            mGame = game.id;
            mBackedUp = false;
            go(Page.REMOVE);
        }));

        LinearLayout row = mScreen.card();
        row.setGravity(Gravity.CENTER_VERTICAL);
        int wide = 0;
        for (SetupButton button : buttons) {
            button.measure(0, 0);
            wide += button.getMeasuredWidth();
        }
        int room = mScreen.roomWidth() - row.getPaddingLeft() - row.getPaddingRight();
        LinearLayout group = new LinearLayout(mScreen);
        group.setOrientation(wide > room ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        for (SetupButton button : buttons) {
            group.addView(button);
        }
        if (room - wide >= mScreen.sp(150)) {
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.addView(words, mScreen.weighted(1));
            row.addView(group);
        } else {
            row.addView(words);
            row.addView(group, mScreen.matchWrap(6));
        }
        return row;
    }

    private SetupButton rowButton(int text, PhoneSetup.Game game, Runnable action) {
        SetupButton button = new SetupButton(mScreen, mScreen.getString(text), false);
        button.setContentDescription(mScreen.getString(R.string.mods_button_of, mScreen.getString(text), game.name));
        button.setOnClickListener(view -> action.run());
        mScreen.addItem(button, (on, ring) -> button.setRing(ring));
        return button;
    }

    private void showPick() {
        boolean controller = SetupActivity.hasController();
        if (!begin(R.string.mods_from_phone, String.valueOf(mNoPicker), String.valueOf(controller))) {
            return;
        }
        mScreen.addText(mScreen.getString(R.string.mods_pick_text));
        if (mNoPicker) {
            mScreen.addDim(mScreen.getString(R.string.mods_no_picker));
        } else {
            mScreen.addDim(mScreen.getString(R.string.mods_pick_note));
            if (controller) {
                mScreen.addDim(mScreen.getString(R.string.mods_pick_controller));
            }
        }
        mScreen.addButton(R.string.setup_back, false, this::goBack);
        mScreen.addButton(R.string.mods_pick_file, false, () -> mNoPicker = !mScreen.pickModFile());
        mScreen.addButton(R.string.folder_choose, true, () -> mNoPicker = !mScreen.pickModFolder());
        mScreen.end();
    }

    private void showFound() {
        if (mIncoming == null && !hasIncoming()) {
            leaveAdd();  // it was added or dropped while this screen was away
            return;
        }
        if (PhoneSetup.status().state.equals(PhoneSetup.MOD_COPYING)) {
            mScreen.openServer(true);  // the PC sends another one
            return;
        }
        if (!mScreen.begin(mIncoming.title, mIncoming.text, mIncoming.note, mProblem)) {
            return;
        }
        if (mName == null) {
            mName = mIncoming.name;
        }
        TextView label = mScreen.text(mScreen.getString(R.string.mods_name), 15, SetupActivity.DIM);
        TextView problem = mScreen.text("", 15, SetupActivity.WRONG);
        problem.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        NameField field = new NameField(mScreen);
        mTyping = false;  // that was in the field before
        field.setId(View.generateViewId());
        label.setLabelFor(field.getId());
        mField = field;

        LinearLayout columns = mScreen.columns(true);
        LinearLayout name = new LinearLayout(mScreen);
        name.setOrientation(LinearLayout.VERTICAL);
        name.addView(label);
        name.addView(field, mScreen.matchWrap(6));
        name.addView(problem, mScreen.matchWrap(6));
        mScreen.addColumn(columns, name, 1);
        mScreen.addItem(field, (on, ring) -> field.setRing(ring));

        LinearLayout words = new LinearLayout(mScreen);
        words.setOrientation(LinearLayout.VERTICAL);
        String[] lines = mIncoming.text.split("\n");
        for (int i = 0; i < lines.length; i++) {
            words.addView(mScreen.text(lines[i], i == 0 ? 17 : 15, i == 0 ? SetupActivity.TEXT : SetupActivity.DIM),
                    mScreen.matchWrap(i == 0 ? 0 : 8));
        }
        if (!mIncoming.note.isEmpty()) {
            words.addView(mScreen.text(mIncoming.note, 15, SetupActivity.DIM), mScreen.matchWrap(8));
        }
        mScreen.addColumn(columns, words, 1.15f);

        if (!mIncoming.state.equals(PhoneSetup.Incoming.ADDING)) {
            mScreen.addButton(R.string.setup_cancel, false, this::drop);
        }
        SetupButton add = mScreen.addButton(mScreen.getString(R.string.mods_add_this), true, this::add);
        Runnable check = () -> {
            String wrong = PhoneSetup.modNameProblem(dataDir(), sharedDir(), mName);
            problem.setText(wrong.isEmpty() ? mProblem : wrong);
            problem.setVisibility(problem.length() > 0 ? View.VISIBLE : View.GONE);
            add.setEnabled(wrong.isEmpty());
            add.setAlpha(wrong.isEmpty() ? 1 : 0.4f);
        };
        field.setText(mName);
        field.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence text, int start, int count, int after) {
            }

            @Override
            public void onTextChanged(CharSequence text, int start, int before, int count) {
            }

            @Override
            public void afterTextChanged(Editable text) {
                mName = text.toString();
                check.run();
            }
        });
        check.run();
        mScreen.end();
    }

    private void add() {
        String name = mName;
        String dataDir = dataDir();
        String sharedDir = sharedDir();
        endTyping();
        if (!PhoneSetup.modNameProblem(dataDir, sharedDir, name).isEmpty()) {
            return;
        }
        mScreen.work(() -> PhoneSetup.modAdd(dataDir, sharedDir, name), (screen, added) -> screen.mods().added(added));
    }

    private void added(PhoneSetup.Added added) {
        if (added.ok && PhoneSetup.hasAllFiles(dataDir())) {
            mGame = added.id;
            go(Page.CHOOSE);
        } else if (added.ok) {
            mScreen.openServer(false);
        } else if (hasIncoming()) {
            mProblem = added.text;
            go(Page.FOUND);
        } else {
            say(mScreen.getString(R.string.mods_not_added), added.text, "", Page.ADD);
        }
    }

    private void drop() {
        String dataDir = dataDir();
        String sharedDir = sharedDir();
        endTyping();
        mScreen.work(() -> PhoneSetup.modDrop(dataDir, sharedDir), (screen, dropped) -> screen.mods().leaveAdd());
    }

    private void showWords() {
        if (!mScreen.begin(mTitle, mText, mNote)) {
            return;
        }
        mScreen.addText(mText);
        mScreen.addDim(mNote);
        mScreen.addButton(R.string.setup_ok, true, this::goOn);
        mScreen.end();
    }

    // ---- removing and backing up ----

    private void showRemove() {
        PhoneSetup.Game game = game(mGame);
        if (game == null) {
            go(Page.MODS);
            return;
        }
        String title = mScreen.getString(R.string.mods_remove_title, game.name);
        String text = game.characters == 0 ? mScreen.getString(R.string.mods_remove_none)
                : mScreen.getResources().getQuantityString(R.plurals.mods_remove_text, game.characters,
                        game.characters);
        if (!mScreen.begin(title, text, String.valueOf(mBackedUp))) {
            return;
        }
        mScreen.addText(text);
        if (mBackedUp) {
            mScreen.addDim(mScreen.getString(R.string.mods_backed_up_first));
        }
        if (game.characters > 0 && !mBackedUp) {
            mScreen.addButton(R.string.mods_back_up_first, false, () -> backUp(game));
        }
        mScreen.addButton(R.string.mods_remove, false, () -> remove(game.id));
        mScreen.addButton(R.string.setup_cancel, true, this::goBack);
        mScreen.end();
    }

    private void remove(String id) {
        String dataDir = dataDir();
        String sharedDir = sharedDir();
        mScreen.work(() -> {
            PhoneSetup.stopAndWait();
            PhoneSetup.folderEnd();
            return PhoneSetup.modRemove(dataDir, sharedDir, id);
        }, (screen, removed) -> screen.mods().removed(removed));
    }

    private void removed(boolean all) {
        if (all) {
            go(Page.MODS);
        } else {
            say(mScreen.getString(R.string.mods_not_removed_title), mScreen.getString(R.string.mods_not_removed_text), "",
                    Page.MODS);
        }
    }

    private void backUp(PhoneSetup.Game game) {
        mGame = game.id;
        String name = game.name.replaceAll("[\\\\/:*?\"<>|]", "-");
        if (!mScreen.pickBackup(mScreen.getString(R.string.mods_backup_file, name, LocalDate.now().toString()))) {
            say(mScreen.getString(R.string.mods_not_backed_up_title), mScreen.getString(R.string.mods_no_picker), "",
                    mPage);
        }
    }

    /** The answer to SetupActivity.pickBackup. */
    void backUpTo(Uri file) {
        ContentResolver resolver = mScreen.getContentResolver();
        String dataDir = dataDir();
        String sharedDir = sharedDir();
        String id = mGame;
        PhoneSetup.stopSoon();
        mScreen.work(() -> writeBackup(resolver, file, dataDir, sharedDir, id),
                (screen, saved) -> screen.mods().backedUp(saved));
    }

    private static boolean writeBackup(ContentResolver resolver, Uri file, String dataDir, String sharedDir, String id) {
        PhoneSetup.stopAndWait();
        PhoneSetup.folderEnd();
        boolean opened = false;
        boolean saved = false;
        try {
            long[] written = null;
            try (ParcelFileDescriptor out = resolver.openFileDescriptor(file, "wt")) {
                opened = out != null;
                written = opened ? PhoneSetup.backUp(dataDir, sharedDir, id, out.getFd()) : null;
            }
            saved = written != null && Arrays.equals(written, readBack(resolver, file));
        } catch (IOException | RuntimeException e) {  // a provider throws what it likes
            Log.w("D2Pocket", "Failed to write the backup", e);
        }
        if (opened && !saved) {
            try {
                DocumentsContract.deleteDocument(resolver, file);  // half a zip must not pass for a backup
            } catch (IOException | RuntimeException e) {
                Log.w("D2Pocket", "Failed to delete the broken backup", e);
            }
        }
        return saved;
    }

    /** Its size and its CRC-32, as PhoneSetup.backUp has them. */
    private static long[] readBack(ContentResolver resolver, Uri file) throws IOException {
        try (InputStream in = resolver.openInputStream(file)) {
            if (in == null) {
                return null;
            }
            CRC32 crc = new CRC32();
            byte[] part = new byte[1 << 16];
            long size = 0;
            for (int count; (count = in.read(part)) >= 0; size += count) {
                crc.update(part, 0, count);
            }
            return new long[] {size, crc.getValue()};
        }
    }

    private void backedUp(boolean saved) {
        if (!saved) {
            say(mScreen.getString(R.string.mods_not_backed_up_title), mScreen.getString(R.string.mods_not_backed_up_text),
                    "", mPage);
        } else if (mPage == Page.REMOVE) {
            mBackedUp = true;
            go(Page.REMOVE);
        } else {
            say(mScreen.getString(R.string.mods_backed_up_title), mScreen.getString(R.string.mods_backed_up_text), "",
                    Page.MODS);
        }
    }

    // ---- the name ----

    boolean isTyping() {
        return mTyping;
    }

    private void beginTyping() {
        mTyping = true;
        mField.setFocusable(true);
        mField.setFocusableInTouchMode(true);
        mField.requestFocus();
        mField.setSelection(mField.length());
        keyboard().showSoftInput(mField, 0);
    }

    void endTyping() {
        if (!mTyping) {
            return;
        }
        mTyping = false;
        keyboard().hideSoftInputFromWindow(mField.getWindowToken(), 0);
        mField.setFocusable(false);
        mScreen.focusMain();
    }

    /** Moves the page up while the keyboard would cover the name. */
    void liftField(View page, WindowInsets insets) {
        int lift = 0;
        if (mTyping) {
            int keyboard = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                    ? insets.getInsets(WindowInsets.Type.ime()).bottom : insets.getSystemWindowInsetBottom();
            int[] at = new int[2];
            mField.getLocationInWindow(at);
            int top = at[1] - (int) page.getTranslationY();
            int bottom = top + mField.getHeight() + Math.round(mScreen.dp(36) * Math.max(1, mScreen.getResources().getConfiguration().fontScale));  // with the line that says what is wrong with it
            lift = Math.max(0, Math.min(top - mScreen.dp(8), bottom - (page.getHeight() - keyboard)));
        }
        page.setTranslationY(-lift);
    }

    private InputMethodManager keyboard() {
        return (InputMethodManager) mScreen.getSystemService(Context.INPUT_METHOD_SERVICE);
    }

    private boolean begin(int title, String... rest) {
        return mScreen.begin(mScreen.getString(title), rest);
    }

    private static GradientDrawable box(int color, int radius, int border, int borderColor) {
        GradientDrawable box = new GradientDrawable();
        box.setColor(color);
        box.setCornerRadius(radius);
        box.setStroke(border, borderColor);
        return box;
    }

    /** Can't be focused until it is pressed: else Android opens the keyboard by itself. */
    private final class NameField extends EditText {
        NameField(Context context) {
            super(context);
            setSingleLine();
            setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_WORDS
                    | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
            setTextColor(NAME);
            setPadding(mScreen.dp(14), mScreen.dp(10), mScreen.dp(14), mScreen.dp(10));
            setMinimumHeight(mScreen.dp(48));
            setFocusable(false);
            setRing(false);
            setOnClickListener(view -> beginTyping());
            setOnEditorActionListener((view, action, event) -> {
                if (action == EditorInfo.IME_ACTION_DONE) {
                    endTyping();
                    return true;
                }
                return false;
            });
        }

        void setRing(boolean ring) {
            setBackground(box(0, mScreen.dp(9), Math.round(mScreen.dp(ring ? 6 : 3) / 2f), ring ? RING : FIELD_BORDER));
        }

        /** Back closes the keyboard and never gets to the screen. */
        @Override
        public boolean onKeyPreIme(int key, KeyEvent event) {
            if (key == KeyEvent.KEYCODE_BACK && event.getAction() == KeyEvent.ACTION_UP) {
                endTyping();
            }
            return super.onKeyPreIme(key, event);
        }
    }

    /** A game to choose. */
    private final class Card extends Button {
        Card(Context context, CharSequence words) {
            super(context);
            setText(words);
            setAllCaps(false);
            setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
            setGravity(Gravity.START | Gravity.TOP);
            setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
            setLineSpacing(mScreen.dp(6), 1);
            setStateListAnimator(null);
            setFocusable(false);
            setMinimumHeight(mScreen.dp(124));
            setPadding(mScreen.dp(20), mScreen.dp(18), mScreen.dp(20), mScreen.dp(18));
            setLook(false, false);
        }

        void setLook(boolean on, boolean ring) {
            setBackground(box(on ? CARD_ON : SetupActivity.CARD, mScreen.dp(12), mScreen.dp(ring ? 3 : 2),
                    ring ? RING : on ? CARD_BORDER_ON : CARD_BORDER));
        }
    }
}
