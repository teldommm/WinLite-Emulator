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
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/** Installs the Direct XInput DLLs into a Wine prefix before its guest starts. */
public final class DirectXInput {
    public static final String EXTRA_ENABLED = "directXInput";
    private static final String TAG = "DirectXInput";
    private static final String ASSETS = "winlite-xinput/";
    private static final String MARKER = "WINLITE-XInput";
    private static final String[] DLLS = {"xinput1_1", "xinput1_2", "xinput1_3",
            "xinput1_4", "xinput9_1_0", "xinputuap"};
    private static final String[] SYSTEM_DIRS = {"system32", "syswow64"};

    private DirectXInput() {}

    public static boolean isEnabled(Container container, Shortcut shortcut) {
        String fallback = container.getExtra(EXTRA_ENABLED, "0");
        return "1".equals(shortcut == null ? fallback : shortcut.getExtra(EXTRA_ENABLED, fallback));
    }

    public static DirectXInputSlots configure(Context context, File prefix, File tmpDir, boolean arm64ec,
                                               boolean enabled, int gamepadMode, Shortcut shortcut, EnvVars env) {
        DirectXInputSlots slots = null;
        try {
            if (!enabled || (gamepadMode != GamepadMode.BOTH && gamepadMode != GamepadMode.XINPUT)) {
                restore(prefix, Arrays.asList(DLLS));
                return null;
            }

            String existing = env.get("WINEDLLOVERRIDES");
            Set<String> manual = overrideNames(existing);
            Set<String> gameDlls = gameDllNames(prefix, shortcut == null ? null : shortcut.path);
            List<String> direct = new ArrayList<>();
            List<String> builtin = new ArrayList<>();
            List<String> restore = new ArrayList<>();
            for (String dll : DLLS) {
                if (manual.contains(dll) || gameDlls.contains(dll)) {
                    restore.add(dll);
                    if (!manual.contains(dll)) builtin.add(dll);
                } else {
                    direct.add(dll);
                }
            }
            restore(prefix, restore);
            if (direct.isEmpty()) return null;

            Map<String, String> checksums = assetChecksums(context);
            slots = DirectXInputSlots.open(tmpDir);
            Files.createDirectories(backupRoot(prefix));
            install(context, prefix, "system32", arm64ec ? "arm64x" : "x86_64", direct, checksums);
            if (systemDir(prefix, "syswow64").isDirectory()) {
                install(context, prefix, "syswow64", "i386", direct, checksums);
            }

            List<String> overrides = new ArrayList<>();
            if (!existing.isEmpty()) overrides.add(existing);
            overrides.add(String.join(",", direct) + "=n,b");
            if (!builtin.isEmpty()) overrides.add(String.join(",", builtin) + "=b");
            env.put("WINEDLLOVERRIDES", String.join(";", overrides));
            env.put(DirectXInputSlots.ENV_SLOTS, slots.environmentValue());
            Log.i(TAG, "Enabled " + direct + (builtin.isEmpty() ? "" : "; Wine XInput for game DLLs " + builtin));
            return slots;
        } catch (IOException | JSONException | LinkageError | SecurityException error) {
            if (slots != null) slots.close();
            try {
                restore(prefix, Arrays.asList(DLLS));
            } catch (IOException | SecurityException restoreError) {
                error.addSuppressed(restoreError);
            }
            Log.w(TAG, "Could not prepare WinLite Direct XInput", error);
            return null;
        }
    }

    private static Map<String, String> assetChecksums(Context context) throws JSONException {
        Map<String, String> result = new HashMap<>();
        JSONArray files = new JSONObject(FileUtils.readString(context, ASSETS + "manifest.json")).getJSONArray("files");
        for (int i = 0; i < files.length(); i++) {
            JSONObject item = files.getJSONObject(i);
            result.put(item.getString("asset"), item.getString("sha256"));
        }
        return result;
    }

    private static void install(Context context, File prefix, String folder, String arch,
                                List<String> dlls, Map<String, String> checksums) throws IOException {
        Path system = systemDir(prefix, folder).toPath();
        if (!Files.isDirectory(system)) throw new IOException("Missing " + system);
        for (String dll : dlls) {
            String filename = dll + ".dll";
            String asset = arch + "/" + filename;
            String expected = checksums.get(asset);
            if (expected == null) throw new IOException("Missing asset checksum for " + asset);
            Path target = system.resolve(filename);
            boolean present = Files.exists(target, LinkOption.NOFOLLOW_LINKS);
            boolean owned = isManaged(target);
            if (owned && expected.equals(sha256(target))) continue;
            if (Files.isDirectory(target, LinkOption.NOFOLLOW_LINKS)) throw new IOException("Invalid DLL path " + target);

            Path staged = Files.createTempFile(system, ".winlite-xinput-", ".tmp");
            try {
                try (InputStream input = context.getAssets().open(ASSETS + asset)) {
                    Files.copy(input, staged, StandardCopyOption.REPLACE_EXISTING);
                }
                if (!expected.equals(sha256(staged)) || !isManaged(staged)) {
                    throw new IOException("Invalid Direct XInput asset " + asset);
                }
                if (present && !owned) {
                    Path original = backup(prefix, folder, filename);
                    Files.createDirectories(original.getParent());
                    move(target, original);
                }
                move(staged, target);
            } finally {
                Files.deleteIfExists(staged);
            }
        }
    }

    private static void restore(File prefix, List<String> dlls) throws IOException {
        if (!Files.isDirectory(backupRoot(prefix))) return;
        IOException failure = null;
        for (String folder : SYSTEM_DIRS) {
            for (String dll : dlls) {
                String filename = dll + ".dll";
                Path target = systemDir(prefix, folder).toPath().resolve(filename);
                Path original = backup(prefix, folder, filename);
                try {
                    boolean owned = isManaged(target);
                    if (!owned && Files.exists(target, LinkOption.NOFOLLOW_LINKS)) continue;
                    if (Files.exists(original, LinkOption.NOFOLLOW_LINKS)) move(original, target);
                    else if (owned) Files.delete(target);
                } catch (IOException error) {
                    if (failure == null) failure = error;
                    else failure.addSuppressed(error);
                }
            }
        }
        if (failure != null) throw failure;
    }

    private static File systemDir(File prefix, String folder) {
        return new File(prefix, "drive_c/windows/" + folder);
    }

    private static Path backup(File prefix, String folder, String filename) {
        return backupRoot(prefix).resolve(folder).resolve(filename);
    }

    private static Path backupRoot(File prefix) {
        return new File(prefix, ".winlite-xinput-originals").toPath();
    }

    private static void move(Path source, Path target) throws IOException {
        Files.move(source, target, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
    }

    private static boolean isManaged(Path path) {
        return Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS) && FileUtils.fileContainsAny(path.toFile(), MARKER);
    }

    private static String sha256(Path path) throws IOException {
        MessageDigest digest;
        try {
            digest = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException error) {
            throw new IllegalStateException(error);
        }
        byte[] buffer = new byte[8192];
        try (InputStream input = Files.newInputStream(path)) {
            int count;
            while ((count = input.read(buffer)) != -1) digest.update(buffer, 0, count);
        }
        StringBuilder hex = new StringBuilder(64);
        for (byte value : digest.digest()) {
            hex.append(Character.forDigit((value & 0xff) >>> 4, 16));
            hex.append(Character.forDigit(value & 0xf, 16));
        }
        return hex.toString();
    }

    static Set<String> overrideNames(String overrides) {
        Set<String> result = new HashSet<>();
        for (String clause : overrides.split(";")) {
            int equals = clause.indexOf('=');
            if (equals < 0) continue;
            for (String name : clause.substring(0, equals).split(",")) result.add(dllName(name));
        }
        return result;
    }

    private static String dllName(String name) {
        String key = name.trim().replace('\\', '/').toLowerCase(Locale.ROOT);
        key = key.substring(key.lastIndexOf('/') + 1);
        if (key.startsWith("*")) key = key.substring(1);
        return key.endsWith(".dll") ? key.substring(0, key.length() - 4) : key;
    }

    static Set<String> gameDllNames(File prefix, String command) {
        Set<String> result = new LinkedHashSet<>();
        if (command == null) return result;
        String path = command.trim().replace('\\', '/');
        int closingQuote = path.startsWith("\"") ? path.indexOf('"', 1) : -1;
        if (closingQuote > 0) path = path.substring(1, closingQuote);
        int exeEnd = path.toLowerCase(Locale.ROOT).indexOf(".exe ");
        if (exeEnd >= 0) path = path.substring(0, exeEnd + 4);
        if (!path.toLowerCase(Locale.ROOT).endsWith(".exe")) return result;
        int slash = path.lastIndexOf('/');
        if (slash < 0) return result;

        File directory;
        if (path.length() > 3 && path.charAt(1) == ':' && path.charAt(2) == '/') {
            String drive = path.substring(0, 2).toLowerCase(Locale.ROOT);
            directory = new File(prefix, "dosdevices/" + drive);
            for (String component : path.substring(3, slash + 1).split("/")) {
                if (component.isEmpty()) continue;
                File child = new File(directory, component);
                if (!child.isDirectory()) {
                    File[] matches = directory.listFiles(file -> file.isDirectory() && file.getName().equalsIgnoreCase(component));
                    if (matches != null && matches.length > 0) child = matches[0];
                }
                directory = child;
            }
        } else if (path.startsWith("/")) {
            directory = new File(path).getParentFile();
        } else {
            return result;
        }
        File[] files = directory.listFiles(File::isFile);
        if (files == null) return result;
        for (File file : files) {
            if (file.getName().toLowerCase(Locale.ROOT).endsWith(".dll")) {
                String name = dllName(file.getName());
                if (Arrays.asList(DLLS).contains(name)) result.add(name);
            }
        }
        return result;
    }
}
