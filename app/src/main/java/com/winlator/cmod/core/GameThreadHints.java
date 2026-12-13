package com.winlator.cmod.core;

import android.annotation.TargetApi;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Build;
import android.os.PowerManager;
import android.util.Log;

/** Event-only Android adapter. The native guest worker owns the ADPF session. */
public final class GameThreadHints implements AutoCloseable {
    public static final String EXTRA_ENABLED = "threadHints";
    private static final String TAG = "GameThreadHints";
    private final Context context;
    private final PowerManager power;
    private final ThreadPlacementController controller;
    private final PowerManager.OnThermalStatusChangedListener thermal;
    private final BroadcastReceiver saver = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            updatePower();
        }
    };
    private boolean registered, listening, closed;

    public static boolean isSupported() {
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU;
    }

    @TargetApi(33)
    public static GameThreadHints create(Context context, ThreadPlacementController controller, long display) {
        if (!isSupported() || display == 0 || !ThreadAffinity.hintsAvailable()) return null;
        PowerManager power = context.getSystemService(PowerManager.class);
        if (power == null) return null;
        GameThreadHints bridge = new GameThreadHints(context, power, controller);
        try {
            context.registerReceiver(bridge.saver,
                    new IntentFilter(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED), Context.RECEIVER_NOT_EXPORTED);
            bridge.registered = true;
            power.addThermalStatusListener(context.getMainExecutor(), bridge.thermal);
            bridge.listening = true;
            controller.setHints(display, bridge.limited());
            return bridge;
        } catch (RuntimeException error) {
            Log.w(TAG, "Power monitoring unavailable", error);
            bridge.close();
            return null;
        }
    }

    @TargetApi(33)
    private GameThreadHints(Context context, PowerManager power, ThreadPlacementController controller) {
        this.context = context;
        this.power = power;
        this.controller = controller;
        thermal = ignored -> updatePower();
    }

    @TargetApi(33)
    private boolean limited() {
        return power.isPowerSaveMode()
                || power.getCurrentThermalStatus() >= PowerManager.THERMAL_STATUS_CRITICAL;
    }

    @TargetApi(33)
    private synchronized void updatePower() {
        if (closed) return;
        try {
            controller.setPowerLimited(limited());
        } catch (RuntimeException error) {
            controller.setPowerLimited(true);
            Log.w(TAG, "Power state unavailable", error);
        }
    }

    @Override @TargetApi(33)
    public synchronized void close() {
        if (closed) return;
        closed = true;
        controller.setHints(0, false);
        if (listening) {
            try { power.removeThermalStatusListener(thermal); }
            catch (RuntimeException error) { Log.w(TAG, "Thermal listener removal failed", error); }
        }
        if (registered) {
            try { context.unregisterReceiver(saver); }
            catch (RuntimeException error) { Log.w(TAG, "Power receiver removal failed", error); }
        }
    }
}
