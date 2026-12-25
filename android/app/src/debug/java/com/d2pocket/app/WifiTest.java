package com.d2pocket.app;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/**
 * Steps through Device::Hold without a Wi-Fi game, in a library built with cmake -DCMAKE_CXX_FLAGS=-DD2_WIFI_TEST=1, while the game is open:
 * adb shell am broadcast -n com.d2pocket.app/.WifiTest --ei need 4 --ei seconds 120
 * Also --ei holder, as Device::Holder; without it the other holders need nothing.
 * --ei busy 45 alone keeps the game's thread busy for 45 s.
 */
public class WifiTest extends BroadcastReceiver {
    private static native void nativeHold(int holder, int need, int secondsLeft);

    private static native void nativeKeepBusy(int seconds);

    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent.hasExtra("busy")) {
            nativeKeepBusy(intent.getIntExtra("busy", 0));
            return;
        }
        nativeHold(intent.getIntExtra("holder", -1), intent.getIntExtra("need", 0), intent.getIntExtra("seconds", 0));
    }
}
