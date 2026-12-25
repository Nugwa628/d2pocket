package com.d2pocket.app;

import android.os.Build;
import android.view.InputDevice;
import android.widget.LinearLayout;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/** The setup screen's pages for copying from a folder on the phone: what FolderJob does, and what comes before it. */
final class FolderPages {
    private static final int NAMES_SHOWN = 3;

    private final SetupActivity mScreen;
    private boolean mStopCopying;
    private boolean mNoPicker;

    FolderPages(SetupActivity screen) {
        mScreen = screen;
    }

    void show() {
        FolderJob job = FolderJob.current();
        if (job == null) {
            if (FolderJob.record(mScreen) != null) {
                showGoOn();
            } else {
                showIntro();
            }
            return;
        }
        switch (job.step()) {
            case OWN_FOLDER:
                showOwnFolder(job);
                break;
            case FILES:
                showFiles(job, PhoneSetup.folderStatus());
                break;
            case CHARACTERS:
                showCharacters(job);
                break;
            case BRINGING:
                showBringing(job);
                break;
            case REPLACE:
                showReplace(job);
                break;
            case DONE:
                showDone(job, PhoneSetup.folderStatus());
                break;
        }
    }

    void goBack() {
        FolderJob job = FolderJob.current();
        if (job == null) {
            mScreen.openPc();
            return;
        }
        switch (job.step()) {
            case FILES:
                if (isCopying(PhoneSetup.folderStatus())) {
                    mStopCopying = !mStopCopying;
                    show();
                } else {
                    drop();
                }
                break;
            case CHARACTERS:
                decline(job);
                break;
            case BRINGING:
                stopBringing(job);
                break;
            case REPLACE:
                answer(job, false);
                break;
            case DONE:
                mScreen.openPc();
                break;
            default:
                drop();
        }
    }

    /** One step up, to the page that chooses the folder or says how a mod can come. */
    private void drop() {
        FolderJob job = FolderJob.current();
        boolean mod = job != null && job.isMod();
        FolderJob.end(mScreen);
        if (mod) {
            mScreen.openMods(ModPages.Page.ADD);
        } else {
            show();
        }
    }

    private void pickMod() {
        FolderJob.end(mScreen);
        mScreen.openMods(ModPages.Page.PICK);
    }

    private void pick() {
        mNoPicker = !mScreen.pickFolder();
        if (mNoPicker && FolderJob.current() != null) {
            FolderJob.end(mScreen);
        }
        show();
    }

    // ---- before there is a job ----

    private void showIntro() {
        boolean limits = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R;
        boolean controller = hasController();
        if (!begin(R.string.folder_intro_title, String.valueOf(mNoPicker), String.valueOf(controller))) {
            return;
        }
        int choose = limits ? R.string.folder_intro_step3
                : Build.VERSION.SDK_INT == Build.VERSION_CODES.Q ? R.string.folder_intro_step3_api29
                : R.string.folder_intro_step3_api26;
        LinearLayout columns = mScreen.columns(true);
        mScreen.addColumn(columns, mScreen.steps(new String[] {
            mScreen.getString(R.string.folder_intro_step1),
            mScreen.getString(R.string.folder_intro_step2),
            mScreen.getString(choose),
        }), 1.2f);
        LinearLayout card = mScreen.card();
        if (mNoPicker) {
            card.addView(mScreen.text(mScreen.getString(R.string.folder_no_picker), 15, SetupActivity.WRONG));
        } else if (limits) {
            card.addView(mScreen.text(mScreen.getString(R.string.folder_intro_limits), 15, SetupActivity.TEXT));
        }
        int gap = card.getChildCount() > 0 ? 8 : 0;
        card.addView(mScreen.text(mScreen.getString(R.string.folder_intro_no_wifi), 15, SetupActivity.TEXT),
                mScreen.matchWrap(gap));
        if (controller) {
            card.addView(mScreen.text(mScreen.getString(R.string.folder_intro_controller), 15, SetupActivity.TEXT),
                    mScreen.matchWrap(8));
        }
        mScreen.addColumn(columns, card, 1);
        mScreen.addDim(mScreen.getString(R.string.folder_intro_version));
        mScreen.addButton(R.string.setup_back, false, mScreen::openPc);
        mScreen.addButton(R.string.folder_choose, true, this::pick);
        mScreen.end();
    }

    /** A controller can't reach the button that chooses the folder on Android's own screen, so the page says so. */
    private static boolean hasController() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device != null && !device.isVirtual() && device.supportsSource(InputDevice.SOURCE_GAMEPAD)) {
                return true;
            }
        }
        return false;
    }

    private void showGoOn() {
        String text = mScreen.getString(R.string.folder_go_on_text, FolderJob.record(mScreen).folder);
        if (!begin(R.string.folder_go_on_title, text, String.valueOf(mNoPicker))) {
            return;
        }
        mScreen.addText(text);
        mScreen.addDim(mScreen.getString(mNoPicker ? R.string.folder_no_picker : R.string.folder_go_on_card));
        // While originals are missing they come first: the page this one is opened from asks for nothing else.
        boolean mod = FolderJob.record(mScreen).mod && PhoneSetup.hasAllFiles(AppSupport.dataDir(mScreen));
        mScreen.addButton(R.string.setup_back, false, mScreen::openPc);
        mScreen.addButton(R.string.folder_choose_another, false, mod ? this::pickMod : this::pick);
        mScreen.addButton(R.string.folder_go_on, true, () -> {
            FolderJob.goOn(mScreen);
            show();
        });
        mScreen.end();
    }

    private void showOwnFolder(FolderJob job) {
        if (!begin(R.string.folder_own_title)) {
            return;
        }
        mScreen.addText(mScreen.getString(R.string.folder_own_text));
        mScreen.addButton(R.string.setup_back, false, this::drop);
        mScreen.addButton(R.string.folder_choose_another, true, job.isMod() ? this::pickMod : this::pick);
        mScreen.end();
    }

    // ---- the files ----

    private static boolean isCopying(PhoneSetup.FolderStatus status) {
        return status.state.equals(PhoneSetup.COPYING) || status.state.equals(PhoneSetup.MOD_COPYING);
    }

    private void showFiles(FolderJob job, PhoneSetup.FolderStatus status) {
        boolean copying = isCopying(status);
        Runnable stop = job.isMod() ? this::drop : mScreen::openPc;
        mStopCopying &= copying;
        if (mStopCopying) {
            mScreen.showStopCopying(R.string.folder_stop_text, stop, () -> {
                mStopCopying = false;
                show();
            });
        } else if (copying) {
            mScreen.showCopying(status, stop);
        } else if (status.state.equals(PhoneSetup.LOOKING) || job.isBusy()) {
            showLooking(job);
        } else if (status.state.equals(PhoneSetup.MOD_FOUND)) {
            FolderJob.end(mScreen);
            mScreen.openMods(ModPages.Page.FOUND);
        } else if (status.state.equals(PhoneSetup.MOD_WINDOWS) || status.state.equals(PhoneSetup.MOD_NOT_YET)
                || status.state.equals(PhoneSetup.MOD_NONE)) {
            mScreen.openMods(ModPages.Page.REFUSED);
        } else {
            showMessage(job, status);
        }
    }

    private void showLooking(FolderJob job) {
        String note = job.isSlow() ? mScreen.getString(R.string.folder_slow) : "";
        if (!begin(R.string.folder_looking_title, note)) {
            return;
        }
        mScreen.addNote(note);
        mScreen.addButton(R.string.setup_cancel, false, this::drop);
        mScreen.end();
    }

    private void showMessage(FolderJob job, PhoneSetup.FolderStatus status) {
        if (!mScreen.begin(status.title, status.state, status.text, status.note, job.folder(),
                String.valueOf(status.canCopy), String.valueOf(status.canKeepPatch))) {
            return;
        }
        mScreen.addText(status.text);
        if (status.state.equals(PhoneSetup.FOUND)) {
            mScreen.addDim(mScreen.getString(R.string.folder_name, job.folder()));
        }
        mScreen.addDim(status.note);
        mScreen.addButton(R.string.setup_back, false, this::drop);
        switch (status.state) {
            case PhoneSetup.FOUND:
                if (status.videoBytes > 0) {
                    mScreen.addButton(mScreen.getString(R.string.folder_copy_videos, size(status.videoBytes)), false,
                            () -> job.copy(true));
                }
                mScreen.addButton(status.copyCount > 0 ? R.string.folder_copy : R.string.folder_no_videos, true,
                        () -> job.copy(false));
                break;
            case PhoneSetup.MISSING:
                if (status.canCopy) {
                    mScreen.addButton(R.string.folder_copy_rest, false, () -> job.copy(false));
                }
                mScreen.addButton(R.string.folder_choose_another, true, this::pick);
                break;
            case PhoneSetup.FOREIGN_PATCH:
                if (status.canKeepPatch) {
                    mScreen.addButton(R.string.folder_keep_patch, false, job::keepPatch);
                } else {
                    mScreen.addButton(R.string.folder_choose_another, false, this::pick);
                    if (status.canCopy) {
                        mScreen.addButton(R.string.folder_copy_rest, false, () -> job.copy(false));
                    }
                }
                mScreen.addButton(R.string.folder_add_mod, true, job::addAsMod);
                break;
            case PhoneSetup.NO_GAME:
            case PhoneSetup.INSTALLER:
                mScreen.addButton(R.string.folder_choose_another, true, this::pick);
                break;
            case PhoneSetup.UNREADABLE:
                mScreen.addButton(R.string.folder_choose_another, false, job.isMod() ? this::pickMod : this::pick);
                mScreen.addButton(R.string.setup_try_again, true, job::again);
                break;
            default:
                mScreen.addButton(R.string.setup_try_again, true, job::again);
        }
        mScreen.end();
    }

    // ---- the characters ----

    private void showCharacters(FolderJob job) {
        String found = mScreen.getString(R.string.folder_characters_text, someOf(job.characters()));
        if (!begin(R.string.folder_characters_title, found)) {
            return;
        }
        mScreen.addText(found);
        mScreen.addDim(mScreen.getString(R.string.folder_characters_note));
        mScreen.addButton(R.string.folder_not_now, false, () -> decline(job));
        mScreen.addButton(R.string.folder_bring, true, () -> {
            job.bringCharacters();
            show();
        });
        mScreen.end();
    }

    private void decline(FolderJob job) {
        if (job.declineCharacters()) {
            show();
        } else {
            drop();
        }
    }

    private void showBringing(FolderJob job) {
        if (!begin(R.string.folder_bringing_title)) {
            return;
        }
        mScreen.addText(someOf(job.characters()));
        mScreen.addButton(R.string.setup_cancel, false, () -> stopBringing(job));
        mScreen.end();
    }

    private void stopBringing(FolderJob job) {
        job.stopBringing();
        show();
    }

    private void showReplace(FolderJob job) {
        String title = mScreen.getString(R.string.folder_replace_title, job.asked());
        if (!mScreen.begin(title, job.newerElsewhere())) {
            return;
        }
        mScreen.addText(mScreen.getString(R.string.folder_replace_text));
        if (!job.newerElsewhere().isEmpty()) {
            mScreen.addText(job.newerElsewhere());
        }
        mScreen.addButton(R.string.folder_replace, false, () -> answer(job, true));
        mScreen.addButton(R.string.folder_keep, true, () -> answer(job, false));
        mScreen.end();
    }

    private void answer(FolderJob job, boolean replace) {
        job.answerReplace(replace);
        show();
    }

    private void showDone(FolderJob job, PhoneSetup.FolderStatus status) {
        List<String> lines = new ArrayList<>();
        for (int i = 0; i < job.doneNames().size(); i++) {
            lines.add(mScreen.getString(wordsFor(job.outcomes().get(i)), job.doneNames().get(i)));
        }
        if (lines.isEmpty() && status.haveAll) {
            lines.add(mScreen.getString(R.string.setup_all_here_text));
        }
        String text = String.join("\n", lines);
        String note = status.haveAll ? lastHint(job, status) : mScreen.getString(R.string.folder_still_missing);
        int title = !status.haveAll || !job.doneNames().isEmpty() ? R.string.folder_done_title
                : R.string.setup_all_here_title;
        String elsewhere = job.elsewhere().isEmpty() ? ""
                : mScreen.getString(R.string.folder_elsewhere, someOf(job.elsewhere()));
        if (!begin(title, text, note, elsewhere, job.keptPatch())) {
            return;
        }
        if (!text.isEmpty()) {
            mScreen.addText(text);
        }
        mScreen.addDim(job.keptPatch());
        mScreen.addDim(note);
        mScreen.addDim(elsewhere);
        mScreen.addButton(R.string.setup_back, !status.haveAll, mScreen::openPc);
        if (status.haveAll) {
            mScreen.addButton(R.string.mods_add, false, () -> {
                FolderJob.end(mScreen);
                mScreen.openMods(ModPages.Page.ADD);
            });
            mScreen.addButton(R.string.setup_play, true, mScreen::play);
        }
        mScreen.end();
    }

    /** That the files can go, but only when nothing would be lost. Never the folder: it can hold other things. */
    private String lastHint(FolderJob job, PhoneSetup.FolderStatus status) {
        List<String> left = new ArrayList<>(job.leftBehind());
        if (status.videoBytes > 0) {
            left.add(0, mScreen.getString(R.string.folder_the_videos));
        }
        if (!left.isEmpty()) {
            return mScreen.getString(R.string.folder_only_there, String.join(", ", left));
        }
        boolean canGo = job.canFolderGo() && status.folderBytes > 0;
        return canGo ? mScreen.getString(R.string.folder_delete_hint, job.gameFolder(), size(status.folderBytes)) : "";
    }

    private static int wordsFor(FolderJob.Outcome outcome) {
        switch (outcome) {
            case ADDED: return R.string.folder_added;
            case REPLACED: return R.string.folder_replaced;
            case SKIPPED: return R.string.folder_skipped;
            case REFUSED: return R.string.folder_refused;
            case TOO_LARGE: return R.string.folder_too_large;
            case UNREADABLE: return R.string.folder_unreadable;
            case NO_SPACE: return R.string.folder_no_space;
            default: return R.string.folder_failed;
        }
    }

    // ---- words ----

    private boolean begin(int title, String... rest) {
        return mScreen.begin(mScreen.getString(title), rest);
    }

    /** "Bob", "Bob and Ann", "Bob, Ann and Eve", "Bob, Ann and 5 more" */
    private String someOf(List<String> names) {
        int count = names.size();
        if (count == 1) {
            return names.get(0);
        }
        int shown = count <= NAMES_SHOWN ? count - 1 : NAMES_SHOWN - 1;
        String last = count <= NAMES_SHOWN ? names.get(count - 1)
                : mScreen.getString(R.string.folder_more, count - shown);
        return mScreen.getString(R.string.folder_and, String.join(", ", names.subList(0, shown)), last);
    }

    /** As the native side writes it: "1.5 GB", "49 MB". */
    private static String size(long bytes) {
        return bytes >= 1000000000 ? String.format(Locale.US, "%.1f GB", bytes / 1e9)
                : Math.max(1, Math.round(bytes / 1e6)) + " MB";
    }
}
