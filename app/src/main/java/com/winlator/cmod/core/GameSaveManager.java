package com.winlator.cmod.core;

import android.os.Environment;
import android.util.Log;

import com.winlator.cmod.container.SaveProfiles;
import com.winlator.cmod.container.SaveRegistry;
import com.winlator.cmod.container.Shortcut;
import com.winlator.cmod.xenvironment.ImageFs;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

/**
 * Per-game save backups: a history of save states, for rolling back a broken or unwanted save
 * (the live saves are in the save profile or the container; a backup is a snapshot of them).
 *
 * Kinds (from the file name): manual "yyyy-MM-dd_HH-mm-ss.zip", kept until deleted; automatic
 * "auto_....zip", made when the game exits if the per-shortcut switch is on and the saves' content
 * differs from the newest backup (path + size + CRC32 of every file, so rewriting a save with the
 * same data or a log changing doesn't count, a deleted file does), newest AUTO_KEEP kept; "before-restore_....zip", the saves as they were
 * before a restore, newest few kept.
 *
 * Backups live beside the public artwork directories:
 *   /storage/emulated/0/Winlator/backups/<Game Name>/
 *
 * Save locations are discovered under the Wine user's common save roots, then persisted in
 * save.json so discovery only has to succeed once. Automatic backups are intentionally scoped:
 * if no per-game root is known they do nothing instead of archiving the whole Wine profile.
 *
 * For a shortcut with a save profile (own/shared), the "Wine profile" read and restored here is
 * its folder in Winlator/saves (same relative layout: AppData, Documents, Saved Games, ...). For a
 * shortcut without one it is the container's users folder; when another game's profile is still
 * linked there, the container's own folders are put back first (SaveProfiles.prepareLocal).
 */
public final class GameSaveManager {
    private static final String TAG = "GameSaveManager";
    public static final String EXTRA_ENABLED = "gameSavesEnabled";
    public static final String EXTRA_AUTO_BACKUP = "autoSaveBackup";
    /** Automatic backups (on game exit) keep the newest AUTO_KEEP; manual ones are never pruned. */
    private static final String AUTO_PREFIX = "auto_";
    private static final String BEFORE_RESTORE_PREFIX = "before-restore_";
    private static final String LEGACY_AUTO_FILE = "auto-latest.zip";
    public static final int AUTO_KEEP = 5;
    private static final int BEFORE_RESTORE_KEEP = 3;
    public static final String KIND_MANUAL = "manual";
    public static final String KIND_AUTO = "auto";
    public static final String KIND_BEFORE_RESTORE = "before-restore";

    private static final String MAP_FILE = "save.json";
    private static final String[] IDENTITY_ROOTS = {
            "AppData/Roaming/FLT",
            "AppData/Roaming/GSE Saves/settings"
    };

    private GameSaveManager() {}

    public static final class BackupResult {
        public final boolean ok;
        public final String path;
        public final int fileCount;
        public final boolean wholeProfile;
        public final String error;

        BackupResult(boolean ok, String path, int fileCount, boolean wholeProfile, String error) {
            this.ok = ok;
            this.path = path;
            this.fileCount = fileCount;
            this.wholeProfile = wholeProfile;
            this.error = error;
        }
    }

    public static final class RestoreResult {
        public final boolean ok;
        public final int fileCount;
        public final String error;

        RestoreResult(boolean ok, int fileCount, String error) {
            this.ok = ok;
            this.fileCount = fileCount;
            this.error = error;
        }
    }

    public static File getBackupsRoot() {
        return new File(Environment.getExternalStorageDirectory(), "Winlator/backups");
    }

    public static File getGameDir(Shortcut shortcut) {
        return new File(getBackupsRoot(), sanitize(shortcut.name));
    }

    public static boolean isEnabled(Shortcut shortcut) {
        return "1".equals(shortcut.getExtra(EXTRA_ENABLED, "0"));
    }

    public static void setEnabled(Shortcut shortcut, boolean enabled) {
        shortcut.putExtra(EXTRA_ENABLED, enabled ? "1" : "0");
        if (!enabled) shortcut.putExtra(EXTRA_AUTO_BACKUP, "0");
        shortcut.saveData();
    }

    public static boolean isAutoBackupEnabled(Shortcut shortcut) {
        return "1".equals(shortcut.getExtra(EXTRA_AUTO_BACKUP, "0"));
    }

    public static void setAutoBackupEnabled(Shortcut shortcut, boolean enabled) {
        shortcut.putExtra(EXTRA_AUTO_BACKUP, enabled ? "1" : "0");
        if (enabled) shortcut.putExtra(EXTRA_ENABLED, "1");
        shortcut.saveData();
    }

    public static boolean shouldAutoBackup(Shortcut shortcut) {
        return isAutoBackupEnabled(shortcut);
    }

    /** All backups of the game, newest first. */
    public static List<File> listBackups(Shortcut shortcut) {
        return listBackups(getGameDir(shortcut));
    }

    private static List<File> listBackups(File dir) {
        File[] files = dir.listFiles((d, name) -> name.toLowerCase(Locale.ROOT).endsWith(".zip"));
        if (files == null || files.length == 0) return new ArrayList<>();
        List<File> list = new ArrayList<>(java.util.Arrays.asList(files));
        list.sort((a, b) -> Long.compare(b.lastModified(), a.lastModified()));
        return list;
    }

    public static File getLatestBackup(Shortcut shortcut) {
        List<File> list = listBackups(shortcut);
        return list.isEmpty() ? null : list.get(0);
    }

    /** manual, auto or before-restore, from the file name. */
    public static String kindOf(File backup) {
        String name = backup.getName();
        if (name.startsWith(AUTO_PREFIX) || name.equals(LEGACY_AUTO_FILE)) return KIND_AUTO;
        if (name.startsWith(BEFORE_RESTORE_PREFIX)) return KIND_BEFORE_RESTORE;
        return KIND_MANUAL;
    }

    /** Keeps the backups folder with the game when its shortcut is renamed. */
    public static void onShortcutRenamed(String oldName, String newName) {
        File from = new File(getBackupsRoot(), sanitize(oldName));
        File to = new File(getBackupsRoot(), sanitize(newName));
        if (!from.isDirectory() || from.getName().equalsIgnoreCase(to.getName())) return;
        if (to.exists()) {
            Log.w(TAG, "Backups of " + newName + " already exist, keeping " + from.getName());
            return;
        }
        if (!from.renameTo(to)) Log.w(TAG, "Could not rename backups " + from + " -> " + to);
    }

    public static List<String> getSaveRoots(Shortcut shortcut) {
        List<String> remembered = loadMap(shortcut);
        if (!remembered.isEmpty()) return remembered;
        return rediscoverSaveRoots(shortcut);
    }

    public static List<String> rediscoverSaveRoots(Shortcut shortcut) {
        List<String> roots = discover(shortcut);
        if (!roots.isEmpty()) saveMap(shortcut, roots);
        return roots;
    }

    public static synchronized BackupResult backup(Shortcut shortcut, boolean automatic) {
        return backup(shortcut, automatic ? KIND_AUTO : KIND_MANUAL, null);
    }

    /**
     * kind: manual (kept forever), auto (game exit; skipped when nothing changed since the newest
     * backup, newest AUTO_KEEP kept) or before-restore (safety copy; newest few kept).
     * protect: a backup that pruning must not delete (the one about to be restored).
     */
    private static BackupResult backup(Shortcut shortcut, String kind, File protect) {
        boolean automatic = KIND_AUTO.equals(kind);
        try {
            File profile = profileDir(shortcut, false);
            if (profile == null || !profile.isDirectory()) {
                return new BackupResult(false, null, 0, false,
                        profile == null ? "No save folder yet: start the game once" : "Wine profile not found");
            }

            // A game's own save profile holds only that game: all of it (minus caches) is its saves.
            // Shared and container folders hold other games too: only the detected save folders.
            List<String> effectiveRoots = scopeRoots(shortcut, profile);
            boolean wholeProfile = effectiveRoots == null && !SaveProfiles.isOwn(shortcut);
            if (automatic && wholeProfile) {
                return new BackupResult(false, null, 0, false, "No per-game save location detected");
            }

            File gameDir = getGameDir(shortcut);
            if (!gameDir.exists() && !gameDir.mkdirs()) {
                return new BackupResult(false, null, 0, wholeProfile, "Could not create backup folder");
            }

            String prefix = automatic ? AUTO_PREFIX : KIND_BEFORE_RESTORE.equals(kind) ? BEFORE_RESTORE_PREFIX : "";
            File out = uniqueBackupFile(gameDir, prefix);
            int count = NativeZip.backup(profile, effectiveRoots, out,
                    automatic && getLatestBackup(shortcut) != null);
            if (count < 0)
                return new BackupResult(false, null, 0, false, "No changes since the last backup");
            if (count == 0)
                return new BackupResult(false, null, 0, wholeProfile, "No save files to back up");
            if (automatic) prune(gameDir, KIND_AUTO, AUTO_KEEP, protect);
            else if (KIND_BEFORE_RESTORE.equals(kind)) prune(gameDir, KIND_BEFORE_RESTORE, BEFORE_RESTORE_KEEP, protect);
            return new BackupResult(true, out.getAbsolutePath(), count, wholeProfile, null);
        } catch (Exception e) {
            Log.e(TAG, "Backup failed", e);
            return new BackupResult(false, null, 0, false,
                    e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName());
        }
    }

    private static File uniqueBackupFile(File dir, String prefix) {
        String stamp = new java.text.SimpleDateFormat("yyyy-MM-dd_HH-mm-ss", Locale.US).format(new java.util.Date());
        File out = new File(dir, prefix + stamp + ".zip");
        int n = 2;
        while (out.exists()) out = new File(dir, prefix + stamp + "-" + n++ + ".zip");
        return out;
    }

    /**
     * What a backup of this game covers: null for everything in the profile (a game's own save
     * profile, or nothing detected), else the detected save folders plus identity and registry.
     */
    private static List<String> scopeRoots(Shortcut shortcut, File profile) {
        if (SaveProfiles.isOwn(shortcut)) return null;
        List<String> roots = getSaveRoots(shortcut);
        if (roots.isEmpty()) return null;
        List<String> effective = new ArrayList<>(roots);
        for (String identityRoot : IDENTITY_ROOTS) {
            if (new File(profile, identityRoot).exists() && !effective.contains(identityRoot)) effective.add(identityRoot);
        }
        if (new File(profile, SaveRegistry.FILE).isFile()) effective.add(SaveRegistry.FILE);
        return effective;
    }

    /** Deletes the oldest backups of one kind beyond keep (never "protect"). */
    private static void prune(File dir, String kind, int keep, File protect) {
        int kept = 0;
        for (File f : listBackups(dir)) {
            if (!kind.equals(kindOf(f))) continue;
            if (protect != null && f.equals(protect)) continue;
            if (++kept > keep && !f.delete()) Log.w(TAG, "Could not prune old backup " + f);
        }
    }

    /**
     * Restores one backup over the game's current saves (files in the backup replace the current
     * ones; others are left alone). The current saves are kept first as a before-restore backup.
     */
    public static synchronized RestoreResult restore(Shortcut shortcut, File archive) {
        if (archive == null || !archive.isFile()) return new RestoreResult(false, 0, "No backup found");
        BackupResult safety = backup(shortcut, KIND_BEFORE_RESTORE, archive);
        if (!safety.ok) Log.i(TAG, "No before-restore backup: " + safety.error);

        try {
            File profile = profileDir(shortcut, true);
            if (profile == null || (!profile.exists() && !profile.mkdirs())) {
                return new RestoreResult(false, 0, "Could not create Wine profile");
            }
            int written = NativeZip.restore(profile, scopeRoots(shortcut, profile), archive, getGameDir(shortcut));
            return new RestoreResult(true, written, null);
        } catch (Exception e) {
            Log.e(TAG, "Restore failed", e);
            return new RestoreResult(false, 0,
                    e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName());
        }
    }

    /**
     * Where the game's save roots are resolved: its save profile when it has one (null if not
     * created yet and create is false), else the container's Wine user folder.
     */
    private static File profileDir(Shortcut shortcut, boolean create) {
        if (SaveProfiles.isEnabled(shortcut)) {
            return create ? SaveProfiles.obtainProfileDir(shortcut) : SaveProfiles.findProfileDir(shortcut);
        }
        // Mode off: the saves are the container's own folders (set aside while a profile is linked).
        if (!ProcessHelper.hasRunningWineProcesses()) {
            try { SaveProfiles.prepareLocal(shortcut.container); }
            catch (java.io.IOException e) {
                Log.e(TAG, "Cannot restore local saves", e);
                return null;
            }
        }
        return new File(shortcut.container.getRootDir(), ".wine/drive_c/users/" + ImageFs.USER);
    }

    private static List<String> loadMap(Shortcut shortcut) {
        File mapFile = new File(getGameDir(shortcut), MAP_FILE);
        if (!mapFile.isFile()) return Collections.emptyList();
        try {
            JSONObject json = new JSONObject(FileUtils.readString(mapFile));
            JSONArray arr = json.optJSONArray("roots");
            if (arr == null) return Collections.emptyList();
            File profile = profileDir(shortcut, false);
            if (profile == null) return Collections.emptyList();
            List<String> valid = new ArrayList<>();
            for (int i = 0; i < arr.length(); i++) {
                String rel = arr.optString(i, "");
                if (!rel.isEmpty() && new File(profile, rel).exists()) valid.add(rel);
            }
            return valid;
        } catch (Exception e) {
            return Collections.emptyList();
        }
    }

    private static void saveMap(Shortcut shortcut, List<String> roots) {
        try {
            File dir = getGameDir(shortcut);
            dir.mkdirs();
            JSONObject json = new JSONObject();
            json.put("game", shortcut.name);
            json.put("roots", new JSONArray(roots));
            json.put("updatedAt", System.currentTimeMillis());
            FileUtils.writeString(new File(dir, MAP_FILE), json.toString(2));
        } catch (Exception e) {
            Log.w(TAG, "Could not persist save map", e);
        }
    }

    private static List<String> discover(Shortcut shortcut) {
        File profile = profileDir(shortcut, false);
        if (profile == null || !profile.isDirectory()) return Collections.emptyList();

        try {
            return NativeZip.discover(profile, shortcut.name, shortcut.path, shortcut.wmClass);
        } catch (java.io.IOException e) {
            Log.w(TAG, "Cannot discover save folders", e);
            return Collections.emptyList();
        }
    }

    private static String sanitize(String name) {
        if (name == null) return "Game";
        String safe = name.replaceAll("[/\\\\:*?\"<>|]", "_").trim();
        return safe.isEmpty() || safe.equals(".") || safe.equals("..") ? "Game" : safe;
    }
}
