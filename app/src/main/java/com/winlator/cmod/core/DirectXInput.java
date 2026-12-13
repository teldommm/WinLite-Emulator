package com.winlator.cmod.core;

import android.content.Context;
import android.util.Log;
import com.winlator.cmod.container.Container;
import com.winlator.cmod.container.Shortcut;
import com.winlator.cmod.inputcontrols.DirectXInputSlots;
import com.winlator.cmod.winhandler.GamepadMode;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.HashMap;

public final class DirectXInput {
    public static final String EXTRA_ENABLED = "directXInput";
    private static final String ASSETS = "winlite-xinput/";
    private static final String TAG = "DirectXInput";
    private static final byte[] EMPTY = new byte[0];

    private DirectXInput() {}

    public static boolean isEnabled(Container container, Shortcut shortcut) {
        String fallback = container.getExtra(EXTRA_ENABLED, "0");
        return "1".equals(shortcut == null ? fallback : shortcut.getExtra(EXTRA_ENABLED, fallback));
    }

    // Only the Android boundary knows about APK assets and their signed manifest.
    private static final class Assets {
        private final Context context;
        private final HashMap<String, String> checksums = new HashMap<>();
        private final MessageDigest digest;

        Assets(Context context) throws NoSuchAlgorithmException {
            this.context = context;
            digest = MessageDigest.getInstance("SHA-256");
        }

        private byte[] verified(String name) throws IOException, JSONException {
            if (checksums.isEmpty()) {
                JSONArray files = new JSONObject(FileUtils.readString(context, ASSETS + "manifest.json"))
                        .getJSONArray("files");
                for (int i = 0; i < files.length(); i++) {
                    JSONObject item = files.getJSONObject(i);
                    checksums.put(item.getString("asset"), item.getString("sha256"));
                }
            }
            String expected = checksums.get(name);
            byte[] data = FileUtils.read(context, ASSETS + name);
            if (expected == null || expected.length() != 64 || data == null)
                throw new IOException("Missing XInput asset or checksum for " + name);
            byte[] hash = digest.digest(data);
            for (int i = 0; i < hash.length; i++) {
                if (Character.digit(expected.charAt(2*i), 16) != ((hash[i] & 255) >>> 4)
                        || Character.digit(expected.charAt(2*i+1), 16) != (hash[i] & 15))
                    throw new IOException("Invalid XInput checksum for " + name);
            }
            return data;
        }
    }

    private static native byte[] prepare(byte[] prefix, byte[] overrides, byte[] command,
            boolean arm64ec, Assets assets) throws IOException, JSONException;

    public static synchronized DirectXInputSlots configure(Context context, File prefix, File tmpDir,
            boolean arm64ec, boolean enabled, int gamepadMode, Shortcut shortcut, EnvVars env) {
        boolean active = enabled && (gamepadMode == GamepadMode.BOTH || gamepadMode == GamepadMode.XINPUT);
        DirectXInputSlots slots = null;
        byte[] root = null;
        try {
            System.loadLibrary("winlator");
            root = prefix.getCanonicalPath().getBytes(StandardCharsets.UTF_8);
            String existing = env.get("WINEDLLOVERRIDES");
            if (active) slots = DirectXInputSlots.open(tmpDir);
            byte[] suffix = prepare(root, active ? existing.getBytes(StandardCharsets.UTF_8) : EMPTY,
                    active && shortcut != null && shortcut.path != null
                            ? shortcut.path.getBytes(StandardCharsets.UTF_8) : EMPTY,
                    arm64ec, active ? new Assets(context) : null);
            if (suffix.length == 0) {
                if (slots != null) slots.close();
                return null;
            }
            env.put("WINEDLLOVERRIDES", (existing.isEmpty() ? "" : existing + ";")
                    + new String(suffix, StandardCharsets.UTF_8));
            env.put(DirectXInputSlots.ENV_SLOTS, slots.environmentValue());
            return slots;
        } catch (IOException | JSONException | LinkageError | SecurityException | NoSuchAlgorithmException error) {
            if (slots != null) slots.close();
            // The installation batch has rolled back. Disable a previous managed
            // installation as well, since this launch has no live slot session.
            if (active && root != null) {
                try {
                    prepare(root, EMPTY, EMPTY, false, null);
                } catch (IOException | JSONException | LinkageError | SecurityException restoreError) {
                    error.addSuppressed(restoreError);
                }
            }
            Log.w(TAG, "Cannot configure Direct XInput", error);
            return null;
        }
    }
}
