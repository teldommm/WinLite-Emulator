package com.winlator.cmod.container;

import android.content.Context;
import android.util.Log;

import com.winlator.cmod.core.FileUtils;

import org.json.JSONObject;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

/**
 * Registry part of save profiles: games that keep progress or settings in HKCU (Unity's
 * PlayerPrefs live in HKCU\Software\&lt;Company&gt;\&lt;Product&gt;, older games too) would lose them when
 * the container changes, because user.reg belongs to the container.
 *
 * Each Wine key section in user.reg carries the time it was last modified ("[Key] 1746463196",
 * Unix seconds). So nothing has to be guessed:
 *  - before launch, the sections kept in &lt;profile&gt;/registry.reg are written into the container's
 *    user.reg (replacing the same keys), and a session marker records the launch time;
 *  - after the game (Wine stopped: wineserver flushes the registry on SIGTERM), every
 *    HKCU\Software section modified since the launch, except Wine/Windows' own keys, is merged
 *    into registry.reg;
 *  - if the session never finished (process killed, crash), the marker is still there and the
 *    export runs before the next launch.
 *
 * The native registry parser keeps Wine section bodies byte-for-byte.
 * Only Wine is stopped while these run, so user.reg is never edited under a running wineserver.
 */
public final class SaveRegistry {
    private static final String TAG = "SaveRegistry";

    public static final String FILE = "registry.reg";
    private static final String SESSION_FILE = "save_registry_session.json";
    private static final String USER_REG = "user.reg";
    static { System.loadLibrary("winlite_files"); }
    private SaveRegistry() {}

    private static native int sync(byte[] from, byte[] to, boolean exporting, long startedAt) throws IOException;
    private static byte[] path(File file) {
        return file.getAbsolutePath().getBytes(StandardCharsets.UTF_8);
    }

    /**
     * Before launch, after the profile is linked: puts the game's saved keys into the container's
     * user.reg and opens a session. Call {@link #finishSession} first for any earlier session.
     */
    static synchronized void beforeLaunch(Context context, Container container, File profile) throws IOException {
        File userReg = new File(new File(container.getRootDir(), ".wine"), USER_REG);
        if (!userReg.isFile()) {
            Log.w(TAG, "No user.reg in container " + container.id + ", registry not synced");
            return;
        }
        File saved = new File(profile, FILE);
        File pending = pendingFile(context, profile, SaveProfiles.readMetaId(profile));
        if (pending.isFile()) {
            sync(path(pending), path(saved), true, 0);
            if (!pending.delete()) throw new IOException("Cannot clear pending registry changes");
        }
        if (saved.isFile()) {
            int count = sync(path(saved), path(userReg), false, 0);
            if (count > 0) Log.i(TAG, "Imported " + count + " registry keys from " + profile.getName());
        }
        writeSession(context, profile, userReg, System.currentTimeMillis() / 1000L);
    }

    /**
     * Exports the keys the game changed during the open session (if any) into its profile and
     * closes the session. Call only while Wine is stopped: after the game exits, and before the
     * next launch (for a session that never finished).
     */
    public static synchronized boolean finishSession(Context context) {
        File marker = sessionFile(context);
        if (marker == null || !marker.isFile()) return true;
        try {
            JSONObject json = new JSONObject(FileUtils.readString(marker));
            File profile = new File(json.getString("profile"));
            File userReg = new File(json.getString("userReg"));
            long started = json.getLong("startedAt");
            if (java.nio.file.Files.notExists(userReg.toPath())) {
                // A deleted container has no hive to export. Retain the old marker for recovery.
                File orphan = new File(marker.getParentFile(), "unresolved-" + UUID.randomUUID() + ".json");
                if (!marker.renameTo(orphan)) throw new IOException("Cannot archive stale registry session");
                Log.w(TAG, "Missing Wine registry, session archived at " + orphan);
                return true;
            }
            try {
                int count = sync(path(userReg), path(new File(profile, FILE)), true, started);
                if (count > 0) Log.i(TAG, "Saved " + count + " registry keys to " + profile.getName());
            } catch (IOException unavailable) {
                // Freeze the delta before another game can change this container's user.reg.
                File pending = pendingFile(context, profile, json.optString("profileId", null));
                sync(path(userReg), path(pending), true, started);
                Log.w(TAG, "Registry changes staged locally for the next profile launch", unavailable);
            }
            if (!marker.delete() && marker.exists()) throw new IOException("Cannot clear registry session");
            return true;
        } catch (Exception e) {
            Log.w(TAG, "Registry export pending", e);
            return false;
        }
    }

    private static File pendingFile(Context context, File profile, String id) {
        byte[] key = id == null || id.isEmpty() ? path(profile) : id.getBytes(StandardCharsets.UTF_8);
        return new File(context.getFilesDir(), "pending-" + UUID.nameUUIDFromBytes(key) + ".reg");
    }

    private static File sessionFile(Context context) {
        if (context == null || context.getFilesDir() == null) return null;
        return new File(context.getFilesDir(), SESSION_FILE);
    }

    private static void writeSession(Context context, File profile, File userReg, long startedAt) throws IOException {
        File marker = sessionFile(context);
        if (marker == null || marker.exists()) throw new IOException("Registry session unavailable");
        try {
            JSONObject json = new JSONObject();
            json.put("profile", profile.getAbsolutePath());
            json.put("profileId", SaveProfiles.readMetaId(profile));
            json.put("userReg", userReg.getAbsolutePath());
            json.put("startedAt", startedAt);
            if (!FileUtils.writeString(marker, json.toString())) throw new IOException("Cannot save session");
        }
        catch (Exception e) {
            throw new IOException("Could not write registry session marker", e);
        }
    }
}
