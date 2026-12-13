package com.winlator.cmod.midi;

import android.content.Context;
import android.net.Uri;
import com.winlator.cmod.core.FileUtils;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.FileOutputStream;

public final class MidiManager {
    public static final String SF2_ASSETS_DIR = "soundfonts";
    public static final String DEFAULT_SF2_FILE = "wt_210k_G.sf2";
    public static final String SF_DIR = "soundfonts";
    public static final int ERROR_UNKNOWN = 0;
    public static final int ERROR_EXIST = 1;
    public static final int ERROR_BADFORMAT = 2;

    public interface OnSoundFontInstalledCallback {
        void onSuccess();
        void onFailed(int reason);
    }

    static boolean validName(String name) {
        return name != null && !name.isEmpty() && !name.equals(".") && !name.equals("..")
                && name.equals(new File(name).getName());
    }

    public static File getSoundFontDir(Context context) {
        return new File(context.getFilesDir(), SF_DIR);
    }

    public static boolean removeSF2File(Context context, String name) {
        return validName(name) && new File(getSoundFontDir(context), name).delete();
    }

    private static synchronized int install(Context context, Uri uri) throws IOException {
        String name = FileUtils.getUriFileName(context, uri);
        if (!validName(name)) return ERROR_UNKNOWN;
        File dir = getSoundFontDir(context);
        if (!dir.isDirectory() && !dir.mkdirs() && !dir.isDirectory()) return ERROR_UNKNOWN;
        File target = new File(dir, name);
        if (target.exists() || DEFAULT_SF2_FILE.equals(name)) return ERROR_EXIST;
        File tmp = File.createTempFile("sf2-", ".tmp", context.getFilesDir());
        try {
            try (InputStream input = context.getContentResolver().openInputStream(uri);
                 FileOutputStream output = new FileOutputStream(tmp)) {
                if (input == null) return ERROR_UNKNOWN;
                byte[] buffer = new byte[65536];
                long total = 0;
                int n;
                while ((n = input.read(buffer)) != -1) {
                    total += n;
                    if (total > 128L * 1024 * 1024) return ERROR_BADFORMAT;
                    output.write(buffer, 0, n);
                }
            }
            if (!MidiHandler.accepts(tmp)) return ERROR_BADFORMAT;
            return tmp.renameTo(target) ? -1 : ERROR_UNKNOWN;
        } finally {
            tmp.delete();
        }
    }

    public static void installSF2File(Context context, Uri uri, OnSoundFontInstalledCallback callback) {
        new Thread(() -> {
            int result;
            try {
                result = install(context.getApplicationContext(), uri);
            } catch (IOException | SecurityException e) {
                result = ERROR_UNKNOWN;
            }
            if (result < 0) callback.onSuccess();
            else callback.onFailed(result);
        }, "WinLite-SF2-Import").start();
    }
}
