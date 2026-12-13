package com.winlator.cmod.core;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.net.Uri;
import android.util.Log;
import java.nio.charset.StandardCharsets;

/** One instance per activity. Native code owns the listener and every accepted socket. */
public final class WineRequestHandler {
    static { System.loadLibrary("ludashix11"); }
    private static final String TAG = "WineRequestHandler";
    private static final int OPEN_URL = 1, WRITE_CLIPBOARD = 2, READ_CLIPBOARD = 3;
    private static final int MAX_CHARS = 524287;
    private final Activity activity;
    private long handle;
    private volatile boolean closed;

    public WineRequestHandler(Activity activity) { this.activity = activity; }

    public synchronized void start() {
        if (closed || handle != 0) return;
        long owned = nativeCreate();
        if (owned == 0) {
            Log.w(TAG, "Wine IPC listener unavailable");
            return;
        }
        handle = owned;
        try {
            new Thread(() -> {
                try {
                    if (!nativeRun(owned)) Log.w(TAG, "Wine IPC loop stopped");
                } finally {
                    synchronized (WineRequestHandler.this) {
                        nativeDestroy(owned);
                        handle = 0;
                    }
                }
            }, "WinLite-wine-ipc").start();
        } catch (RuntimeException | Error failure) {
            nativeDestroy(owned);
            handle = 0;
            throw failure;
        }
    }

    public synchronized void stop() {
        if (closed) return;
        closed = true;
        if (handle != 0) nativeStop(handle);
    }

    // One callback per complete request. Clipboard reads and writes stay in wire order.
    private byte[] dispatch(int code, byte[] payload) {
        if (closed) return null;
        try {
            if (code == OPEN_URL) {
                Uri uri = Uri.parse(new String(payload, StandardCharsets.UTF_8));
                if (!"https".equalsIgnoreCase(uri.getScheme()) && !"http".equalsIgnoreCase(uri.getScheme()))
                    return null;
                if (uri.getHost() == null || uri.getHost().isEmpty()) return null;
                activity.runOnUiThread(() -> {
                    if (closed || activity.isFinishing() || activity.isDestroyed()) return;
                    try { activity.startActivity(new Intent(Intent.ACTION_VIEW, uri)); }
                    catch (RuntimeException ignored) { Log.w(TAG, "Cannot open web link"); }
                });
                return null;
            }
            ClipboardManager manager = activity.getSystemService(ClipboardManager.class);
            if (manager == null) return null;
            if (code == WRITE_CLIPBOARD) {
                String text = new String(payload, StandardCharsets.UTF_16LE).replace("\0", "");
                manager.setPrimaryClip(ClipData.newPlainText("", text));
            } else if (code == READ_CLIPBOARD) {
                ClipData clip = manager.getPrimaryClip();
                CharSequence text = clip == null || clip.getItemCount() == 0 ? null : clip.getItemAt(0).getText();
                if (text == null) return new byte[0];
                if (text.length() > MAX_CHARS) return null;
                return text.toString().getBytes(StandardCharsets.UTF_16LE);
            }
        } catch (RuntimeException ignored) {
            Log.w(TAG, "Android service unavailable");
        }
        return null;
    }

    private static native long nativeCreate();
    private native boolean nativeRun(long handle);
    private static native void nativeStop(long handle);
    private static native void nativeDestroy(long handle);
}
