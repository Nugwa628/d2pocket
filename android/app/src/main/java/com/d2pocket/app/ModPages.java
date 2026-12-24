package com.d2pocket.app;

/** The setup screen's pages for mods: choosing the game, the list, adding and removing. A stub, W4's to fill. */
final class ModPages {
    /** FOUND asks for the name of the mod that came in (PhoneSetup.modIncoming); REFUSED shows the status's words. */
    enum Page { CHOOSE, MODS, ADD, FOUND, REFUSED, REMOVE }

    private final SetupActivity mScreen;

    ModPages(SetupActivity screen) {
        mScreen = screen;
    }
}
