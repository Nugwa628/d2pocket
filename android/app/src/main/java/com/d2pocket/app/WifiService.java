package com.d2pocket.app;

import android.Manifest;
import android.app.Activity;
import android.app.ActivityManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.RouteInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.net.Inet4Address;
import java.nio.ByteBuffer;

/**
 * Android's part in playing over the same Wi-Fi: the locks, the notification and the networks, asked for by
 * WifiAndroid.cpp. The service itself runs only while the player hosts. State without a note is the main thread's.
 */
public class WifiService extends Service {
    static final int ASK_NOTIFICATIONS = 41140;

    // Device::Need in WifiDevice.h.
    private static final int NONE = 0;
    private static final int PLAYING = 2;
    private static final int HOSTING = 3;
    private static final int WAITING = 4;
    private static final int ENDING = 5;

    private static final String TAG = "D2Pocket";
    private static final String CHANNEL = "wifi";
    private static final String ACTION_END = "com.d2pocket.app.END_WIFI_GAME";
    private static final int NOTIFICATION = 1;
    /** The longest a gate takes to end a game. It counts its times itself; what follows only helps where it no longer does. */
    private static final int ENDING_MS = 25000;
    private static final int MARGIN_MS = 5000;
    /** How long a gate that is still ending keeps the process of a closed game. */
    private static final int END_MS = ENDING_MS + MARGIN_MS;
    private static final int THREAD_LOOKS = 60;
    private static final int THREAD_LOOK_MS = 1000;
    private static final int WAKE_MOST_MS = 180000;
    private static final int SAME_DEADLINE_MS = 2000;

    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final Object ASKED = new Object();

    private static int sAsked;  // the newest need, set at once on any thread, under ASKED
    private static int sOrder;  // its number, under ASKED

    private static Context sContext;
    private static int sNeed;
    private static boolean sSearch;
    private static long sDeadline;
    private static boolean sVisible;
    private static boolean sStarting;
    private static WifiService sService;
    private static boolean sEndsProcess;
    private static boolean sToldEnd;  // the gate, once for each hosted game
    private static int sLooks;  // at SDL's thread, once the hosted game has ended

    private static WifiManager.MulticastLock sMulticast;
    private static WifiManager.WifiLock sQuick;
    private static PowerManager.WakeLock sAwake;
    private static boolean sWatches;

    static native void nativeNoteNetwork();

    /** The button in the notification. */
    static native void nativeNoteEndGame();

    /** The player closed the app. */
    static native void nativeCloseGame();

    // ---- from WifiAndroid.cpp, on any thread; none of them waits ----

    /** Device::Held in WifiHolders.h: the threads may come here late, and a higher order is newer. */
    static void hold(int need, int secondsLeft, boolean search, int order) {
        long deadline = SystemClock.elapsedRealtime() + (need == ENDING ? ENDING_MS : secondsLeft * 1000L);
        synchronized (ASKED) {
            if (order <= sOrder) {
                return;
            }
            sOrder = order;
            sAsked = need;
            ASKED.notifyAll();
            MAIN.post(() -> apply(need, deadline, search));
        }
    }

    private static boolean lacksPermission() {
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                && sContext.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED;
    }

    /** Whether askNotifications would have Android ask the player now. After two refusals Android asks no more. */
    static boolean notificationsNeedAsking() {
        Activity activity = (Activity) D2PocketActivity.getContext();
        return activity != null && lacksPermission() && (noteRefusal(activity) || !refusedOnce().exists());
    }

    /** Not in a backup, as the permission isn't either. */
    private static File refusedOnce() {
        return new File(sContext.getNoBackupFilesDir(), "notifications-refused-once");
    }

    /** True after the first refusal only: noted, as Android answers the same before it and after the second. */
    private static boolean noteRefusal(Activity activity) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU
                || !activity.shouldShowRequestPermissionRationale(Manifest.permission.POST_NOTIFICATIONS)) {
            return false;
        }
        try {
            refusedOnce().createNewFile();
        } catch (IOException e) {
            Log.e(TAG, "Wi-Fi game: the refusal of notifications could not be noted", e);
        }
        return true;
    }

    /** Whether a notification may be shown now. Where the player can still be asked, Android asks. */
    static boolean askNotifications() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU && lacksPermission()) {
            MAIN.post(() -> {
                Activity activity = (Activity) D2PocketActivity.getContext();
                if (activity != null) {
                    activity.requestPermissions(new String[] { Manifest.permission.POST_NOTIFICATIONS }, ASK_NOTIFICATIONS);
                }
            });
            return false;
        }
        return sContext.getSystemService(NotificationManager.class).areNotificationsEnabled();
    }

    /** The battery setting "Restricted": Android then stops the service about a minute after the player left. */
    static boolean batteryRestricted() {
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.P
                && sContext.getSystemService(ActivityManager.class).isBackgroundRestricted();
    }

    /** One line for each network Android names: 1 for Wi-Fi or 0, its handle, its gateway or 0, its interface. A hotspot is none of them. */
    @SuppressWarnings("deprecation")
    static String networks() {
        ConnectivityManager manager = sContext.getSystemService(ConnectivityManager.class);
        StringBuilder lines = new StringBuilder();
        for (Network network : manager.getAllNetworks()) {
            LinkProperties link = manager.getLinkProperties(network);
            NetworkCapabilities can = manager.getNetworkCapabilities(network);
            if (link == null || link.getInterfaceName() == null) {
                continue;
            }
            // A VPN has the transports of the network below it too.
            boolean wifi = can != null && can.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
                    && !can.hasTransport(NetworkCapabilities.TRANSPORT_VPN);
            lines.append(wifi ? 1 : 0).append(' ').append(network.getNetworkHandle()).append(' ')
                    .append(gateway(link)).append(' ').append(link.getInterfaceName()).append('\n');
        }
        return lines.toString();
    }

    /** As a number, like Interface::nGateway. */
    private static long gateway(LinkProperties link) {
        for (RouteInfo route : link.getRoutes()) {
            if (route.isDefaultRoute() && route.getGateway() instanceof Inet4Address) {
                return ByteBuffer.wrap(route.getGateway().getAddress()).getInt() & 0xFFFFFFFFL;
            }
        }
        return 0;
    }

    // ---- from D2PocketActivity ----

    static void setContext(Context context) {
        sContext = context;
    }

    static void setVisible(boolean visible) {
        sVisible = visible;
        startIfNeeded();
    }

    /** The player has answered: Android drops a notification that came before the permission. */
    static void noteAnswer(Activity activity) {
        noteRefusal(activity);
        if (sService != null && sNeed >= HOSTING) {
            sService.update();
        }
    }

    static void closeGame() {
        if (sNeed == HOSTING || sNeed == WAITING) {
            nativeCloseGame();
        }
    }

    /** Before this process is given up for a new one: waits, so that a hosted game can end. */
    static void endGame(int ms) {
        closeGame();
        long end = SystemClock.uptimeMillis() + ms;
        synchronized (ASKED) {
            try {
                for (long left = ms; sAsked >= HOSTING && left > 0; left = end - SystemClock.uptimeMillis()) {
                    ASKED.wait(left);
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
    }

    /** True when a hosted game is still ending: this class then ends the process, after END_MS at the latest, or up to THREAD_LOOKS later while SDL's thread runs on. */
    static boolean endsProcess() {
        if (sNeed < HOSTING) {
            return false;
        }
        if (!sEndsProcess) {
            sEndsProcess = true;
            MAIN.postDelayed(() -> apply(NONE, 0, false), END_MS);
        }
        return true;
    }

    // ---- the state ----

    private static void apply(int need, long deadline, boolean search) {
        boolean sameTime = need != WAITING || Math.abs(deadline - sDeadline) < SAME_DEADLINE_MS;
        if (need == sNeed && search == sSearch && sameTime) {
            return;
        }
        if (need != sNeed || !sameTime) {
            sDeadline = deadline;
        }
        sNeed = need;
        sSearch = search;
        holdLocks();
        watchNetworks(need >= HOSTING);
        if (need < HOSTING) {
            sToldEnd = false;
            if (sService != null) {
                sService.end();
            }
            if (sEndsProcess && sLooks == 0) {
                endProcess();
            }
        } else if (sService != null) {
            sService.update();
        } else {
            startIfNeeded();
        }
    }

    /** Not under a game's thread that still ends. One that missed SDL's quit never does, and runs in a circle at full load: it goes at the last look. */
    private static void endProcess() {
        boolean ended = D2PocketActivity.hasGameEnded();
        if (!ended && sLooks++ < THREAD_LOOKS) {
            MAIN.postDelayed(WifiService::endProcess, THREAD_LOOK_MS);
            return;
        }
        if (!ended) {
            Log.e(TAG, "Wi-Fi game: the game's thread has not ended");
        }
        Process.killProcess(Process.myPid());
    }

    private static void startIfNeeded() {
        // Android 12 and later refuse a start from the background; the next onStart comes here again.
        if (sNeed < HOSTING || sService != null || sStarting || !sVisible) {
            return;
        }
        try {
            sStarting = sContext.startForegroundService(new Intent(sContext, WifiService.class)) != null;
        } catch (IllegalStateException e) {
            Log.e(TAG, "Wi-Fi game: Android did not start the service", e);
        }
    }

    private static void holdLocks() {
        if (sAwake == null) {
            WifiManager wifi = sContext.getSystemService(WifiManager.class);
            if (wifi != null) {  // null on a device without Wi-Fi
                sMulticast = wifi.createMulticastLock("D2Pocket:search");
                sMulticast.setReferenceCounted(false);
                sQuick = wifi.createWifiLock(quickMode(), "D2Pocket:game");
                sQuick.setReferenceCounted(false);
            }
            sAwake = sContext.getSystemService(PowerManager.class)
                    .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "D2Pocket:waiting");
            sAwake.setReferenceCounted(false);
        }
        if (sMulticast != null) {
            if (sSearch) {
                sMulticast.acquire();
            } else {
                sMulticast.release();
            }
            if (sNeed == PLAYING || sNeed == HOSTING) {
                sQuick.acquire();
            } else {
                sQuick.release();
            }
        }
        if (sNeed == WAITING || sNeed == ENDING) {
            long left = Math.max(0, sDeadline - SystemClock.elapsedRealtime());
            sAwake.acquire(Math.min(left + MARGIN_MS, WAKE_MOST_MS));
        } else {
            sAwake.release();
        }
    }

    @SuppressWarnings("deprecation")
    private static int quickMode() {
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
                ? WifiManager.WIFI_MODE_FULL_LOW_LATENCY : WifiManager.WIFI_MODE_FULL_HIGH_PERF;
    }

    // ---- the networks ----

    private static final ConnectivityManager.NetworkCallback NETWORKS = new ConnectivityManager.NetworkCallback() {
        @Override
        public void onLinkPropertiesChanged(Network network, LinkProperties link) {
            nativeNoteNetwork();
        }

        @Override
        public void onLost(Network network) {
            nativeNoteNetwork();
        }
    };

    private static final BroadcastReceiver HOTSPOT = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            nativeNoteNetwork();
        }
    };

    private static void watchNetworks(boolean watch) {
        if (watch == sWatches) {
            return;
        }
        sWatches = watch;
        ConnectivityManager manager = sContext.getSystemService(ConnectivityManager.class);
        if (watch) {
            manager.registerNetworkCallback(new NetworkRequest.Builder()
                    .addTransportType(NetworkCapabilities.TRANSPORT_WIFI).build(), NETWORKS, MAIN);
            // The own hotspot is no network to a callback. Android sends this to everybody, though its documents don't name it.
            IntentFilter tethering = new IntentFilter("android.net.conn.TETHER_STATE_CHANGED");
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                sContext.registerReceiver(HOTSPOT, tethering, Context.RECEIVER_EXPORTED);
            } else {
                sContext.registerReceiver(HOTSPOT, tethering);
            }
        } else {
            manager.unregisterNetworkCallback(NETWORKS);
            sContext.unregisterReceiver(HOTSPOT);
        }
    }

    // ---- the service ----

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_END.equals(intent.getAction())) {
            if (sNeed >= HOSTING) {
                Log.i(TAG, "Wi-Fi game: End game was pressed");
                tellEnd();
            } else {
                stopSelf(startId);
            }
            return START_NOT_STICKY;
        }
        sStarting = false;
        sService = this;
        // Also when nobody needs it any more: after startForegroundService Android ends an app that leaves this out.
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                startForeground(NOTIFICATION, build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
            } else {
                startForeground(NOTIFICATION, build());
            }
        } catch (IllegalStateException e) {
            Log.e(TAG, "Wi-Fi game: Android did not let the service stay", e);
            end();
            return START_NOT_STICKY;
        }
        if (sNeed < HOSTING) {
            end();
        }
        return START_NOT_STICKY;
    }

    /** Swiped away: the game's card, or the setup's, which is no matter here. */
    @Override
    public void onTaskRemoved(Intent rootIntent) {
        if (new ComponentName(this, D2PocketActivity.class).equals(rootIntent.getComponent())) {
            closeGame();
            endsProcess();
        }
    }

    @Override
    public void onDestroy() {
        if (sService == this) {  // not by end(): Android stopped it
            sService = null;
            Log.w(TAG, "Wi-Fi game: Android stopped the service");
            if (sVisible) {
                startIfNeeded();
            } else if (sNeed == WAITING) {
                tellEnd();  // now, while the process still runs and everybody can get the last save
            }
        }
        super.onDestroy();
    }

    private static void tellEnd() {
        if (!sToldEnd) {
            sToldEnd = true;
            nativeNoteEndGame();
        }
    }

    private void end() {
        sService = null;
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    private void update() {
        getSystemService(NotificationManager.class).notify(NOTIFICATION, build());
    }

    private Notification build() {
        NotificationManager manager = getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel(CHANNEL, getString(R.string.wifi_channel),
                NotificationManager.IMPORTANCE_LOW));
        Notification.Builder builder = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(R.drawable.ic_wifi_game)
                .setCategory(Notification.CATEGORY_SERVICE)
                .setVisibility(Notification.VISIBILITY_PUBLIC)
                .setOngoing(true)
                .setShowWhen(false);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        }
        if (!sEndsProcess) {
            builder.setContentIntent(PendingIntent.getActivity(this, 0,
                    new Intent(this, D2PocketActivity.class).setAction(Intent.ACTION_MAIN)
                            .addCategory(Intent.CATEGORY_LAUNCHER).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                    PendingIntent.FLAG_IMMUTABLE));
        }
        boolean restricted = sNeed != ENDING && batteryRestricted();
        if (restricted) {
            String text = getString(R.string.wifi_restricted);
            builder.setContentText(text).setStyle(new Notification.BigTextStyle().bigText(text));
        }
        if (sNeed == WAITING) {
            PendingIntent end = PendingIntent.getService(this, 0,
                    new Intent(this, WifiService.class).setAction(ACTION_END), PendingIntent.FLAG_IMMUTABLE);
            long left = sDeadline - SystemClock.elapsedRealtime();
            return builder.setContentTitle(getString(R.string.wifi_waiting))
                    .setWhen(System.currentTimeMillis() + left)
                    .setShowWhen(!restricted)
                    .setUsesChronometer(!restricted)
                    .setChronometerCountDown(!restricted)
                    .addAction(new Notification.Action.Builder(null, getString(R.string.wifi_end_game), end).build())
                    .build();
        }
        return builder.setContentTitle(getString(sNeed == ENDING ? R.string.wifi_ending : R.string.wifi_playing)).build();
    }
}
